#include "SukunaSlash/SliceableBuildingPieceActor.h"

#include "Components/DynamicMeshComponent.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/BodyInstance.h"
#include "SukunaSlash/SliceableBuildingActor.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SliceableBuildingPieceActor)

DEFINE_LOG_CATEGORY_STATIC(LogSliceableBuildingPiece, Log, All);

ASliceableBuildingPieceActor::ASliceableBuildingPieceActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = false;

	bReplicates = true;
	SetReplicateMovement(true);
	SetPhysicsReplicationMode(EPhysicsReplicationMode::PredictiveInterpolation);
	NetDormancy = DORM_Awake;
	SetNetUpdateFrequency(60.0f);
	SetMinNetUpdateFrequency(5.0f);

	PieceMeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("PieceMeshComponent"));
	PieceMeshComponent->SetMobility(EComponentMobility::Movable);
	PieceMeshComponent->SetGenerateOverlapEvents(false);
	PieceMeshComponent->SetNotifyRigidBodyCollision(true);
	PieceMeshComponent->SetUseCCD(false);
	ConfigureInteractiveBuildingCollision(*PieceMeshComponent);

	SetRootComponent(PieceMeshComponent);
}

void ASliceableBuildingPieceActor::ConfigureInteractiveBuildingCollision(UDynamicMeshComponent& MeshComponent)
{
	// 使用 WorldDynamic 而非 Destructible，避开 YanPawnCapsule 对 ECC_Destructible 的默认 Ignore，
	// 保证大块建筑在 PVP 中严格阻挡角色走位、射击弹道与视线。
	MeshComponent.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	MeshComponent.SetCollisionObjectType(ECC_WorldDynamic);
	MeshComponent.SetCollisionResponseToAllChannels(ECR_Block);
	MeshComponent.SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);

	// 始终走简化 Chaos 凸包碰撞并同步构建（<=24面凸包耗时极低），确保同帧即可安全激活刚体物理
	MeshComponent.CollisionType = ECollisionTraceFlag::CTF_UseSimpleAsComplex;
	MeshComponent.bEnableComplexCollision = false;
	MeshComponent.bUseAsyncCooking = false;
	MeshComponent.SetDeferredCollisionUpdatesEnabled(false, false);
}

void ASliceableBuildingPieceActor::BeginPlay()
{
	Super::BeginPlay();

	if (PieceMeshComponent != nullptr)
	{
		PieceMeshComponent->OnComponentSleep.AddDynamic(this, &ThisClass::HandleComponentSleep);
		PieceMeshComponent->OnComponentWake.AddDynamic(this, &ThisClass::HandleComponentWake);
	}

	if (!HasAuthority())
	{
		TryBindLocalGeometryFromBuilding();
	}
}

void ASliceableBuildingPieceActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASliceableBuildingPieceActor, OwningBuilding);
	DOREPLIFETIME(ASliceableBuildingPieceActor, PieceId);
	DOREPLIFETIME(ASliceableBuildingPieceActor, bPhysicsActivated);
}

bool ASliceableBuildingPieceActor::CanBeSliced() const
{
	return !bConsumedBySubSlice && IsValid(OwningBuilding) && PieceId != INDEX_NONE;
}

ASliceableBuildingActor* ASliceableBuildingPieceActor::GetOwningBuilding() const
{
	return OwningBuilding;
}

int32 ASliceableBuildingPieceActor::GetSlicePieceId() const
{
	return PieceId;
}

bool ASliceableBuildingPieceActor::TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash)
{
	if (!HasAuthority() || !CanBeSliced())
	{
		return false;
	}

	return OwningBuilding->SubmitWorldSliceForPiece(PieceId, WorldSlash);
}

void ASliceableBuildingPieceActor::InitializeFromSliceResult(
	ASliceableBuildingActor* InOwningBuilding,
	const int32 InPieceId,
	UE::Geometry::FDynamicMesh3&& InMesh,
	const FKAggregateGeom& InConvexCollision,
	const TArray<UMaterialInterface*>& InMaterials,
	const float InMassKg,
	const FVector& InInitialLinearVelocity,
	const FVector& InInitialAngularVelocity,
	const float InSlideDelaySeconds)
{
	OwningBuilding = InOwningBuilding;
	PieceId = InPieceId;
	PendingLinearVelocity = InInitialLinearVelocity;
	PendingAngularVelocity = InInitialAngularVelocity;

	ApplyMeshAndCollisionInternal(InMesh, InConvexCollision, InMaterials, InMassKg);

	if (InSlideDelaySeconds > UE_KINDA_SMALL_NUMBER && GetWorld() != nullptr)
	{
		// 居合红痕停顿期间先保持静态展示切缝，到期再激活 Chaos 刚体滑落
		PieceMeshComponent->SetSimulatePhysics(false);
		bPhysicsActivated = false;

		GetWorld()->GetTimerManager().SetTimer(
			SlideDelayTimerHandle,
			this,
			&ThisClass::ActivatePhysicsAndApplyImpulse,
			InSlideDelaySeconds,
			false);
	}
	else
	{
		ActivatePhysicsAndApplyImpulse();
	}

	UE_LOGF(LogSliceableBuildingPiece, Verbose,
		"ASliceableBuildingPieceActor initialized on authority. Building=%ls PieceId=%d Mass=%.1fkg Delay=%.3fs",
		*GetNameSafe(OwningBuilding), PieceId, InMassKg, InSlideDelaySeconds);
}

void ASliceableBuildingPieceActor::ApplyReplicatedGeometry(
	const UE::Geometry::FDynamicMesh3& InMesh,
	const FKAggregateGeom& InConvexCollision,
	const TArray<UMaterialInterface*>& InMaterials,
	const float InMassKg)
{
	ApplyMeshAndCollisionInternal(InMesh, InConvexCollision, InMaterials, InMassKg);

	if (bPhysicsActivated && PieceMeshComponent != nullptr && !PieceMeshComponent->IsSimulatingPhysics())
	{
		PieceMeshComponent->SetSimulatePhysics(true);
		PieceMeshComponent->WakeAllRigidBodies();
	}
}

void ASliceableBuildingPieceActor::MarkConsumedBySubSlice()
{
	bConsumedBySubSlice = true;
	if (GetWorld() != nullptr)
	{
		GetWorld()->GetTimerManager().ClearTimer(SlideDelayTimerHandle);
	}

	if (PieceMeshComponent != nullptr)
	{
		PieceMeshComponent->SetSimulatePhysics(false);
		PieceMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		PieceMeshComponent->SetVisibility(false, true);
	}

	if (HasAuthority())
	{
		SetNetDormancy(DORM_Awake);
		ForceNetUpdate();
		Destroy();
	}
}

void ASliceableBuildingPieceActor::OnRep_PieceIdentity()
{
	TryBindLocalGeometryFromBuilding();
}

void ASliceableBuildingPieceActor::OnRep_PhysicsActivated()
{
	if (bPhysicsActivated && bGeometryApplied && PieceMeshComponent != nullptr && !PieceMeshComponent->IsSimulatingPhysics())
	{
		PieceMeshComponent->SetSimulatePhysics(true);
		PieceMeshComponent->WakeAllRigidBodies();
	}
}

void ASliceableBuildingPieceActor::HandleComponentSleep(UPrimitiveComponent* SleepingComponent, FName BoneName)
{
	if (HasAuthority() && !bConsumedBySubSlice)
	{
		// 大块残骸落地休眠后切入完全休眠，PVP 网络同步带宽归零
		SetNetDormancy(DORM_DormantAll);
	}
}

void ASliceableBuildingPieceActor::HandleComponentWake(UPrimitiveComponent* WakingComponent, FName BoneName)
{
	if (HasAuthority() && !bConsumedBySubSlice)
	{
		SetNetDormancy(DORM_Awake);
		ForceNetUpdate();
	}
}

void ASliceableBuildingPieceActor::ActivatePhysicsAndApplyImpulse()
{
	if (bConsumedBySubSlice || PieceMeshComponent == nullptr)
	{
		return;
	}

	bPhysicsActivated = true;
	SetNetDormancy(DORM_Awake);

	PieceMeshComponent->SetSimulatePhysics(true);
	PieceMeshComponent->WakeAllRigidBodies();

	if (!PendingLinearVelocity.IsNearlyZero())
	{
		PieceMeshComponent->SetPhysicsLinearVelocity(PendingLinearVelocity, false);
	}
	if (!PendingAngularVelocity.IsNearlyZero())
	{
		PieceMeshComponent->SetPhysicsAngularVelocityInRadians(PendingAngularVelocity, false);
	}

	if (HasAuthority())
	{
		ForceNetUpdate();
	}
}

void ASliceableBuildingPieceActor::TryBindLocalGeometryFromBuilding()
{
	if (bGeometryApplied || !IsValid(OwningBuilding) || PieceId == INDEX_NONE)
	{
		return;
	}

	OwningBuilding->TryProvideClientPieceGeometry(PieceId, this);
}

void ASliceableBuildingPieceActor::ApplyMeshAndCollisionInternal(
	const UE::Geometry::FDynamicMesh3& InMesh,
	const FKAggregateGeom& InConvexCollision,
	const TArray<UMaterialInterface*>& InMaterials,
	const float InMassKg)
{
	if (PieceMeshComponent == nullptr)
	{
		return;
	}

	ConfigureInteractiveBuildingCollision(*PieceMeshComponent);
	PieceMeshComponent->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
	PieceMeshComponent->ConfigureMaterialSet(InMaterials, true);

	UE::Geometry::FDynamicMesh3 CopyMesh = InMesh;
	PieceMeshComponent->SetMesh(MoveTemp(CopyMesh));
	PieceMeshComponent->SetSimpleCollisionShapes(InConvexCollision, /*bUpdateCollision=*/true);

	if (FBodyInstance* BodyInst = PieceMeshComponent->GetBodyInstance())
	{
		BodyInst->bOverrideMass = true;
		BodyInst->SetMassOverride(FMath::Max(InMassKg, 20.0f), true);
		BodyInst->UpdateMassProperties();
	}

	bGeometryApplied = true;
}
