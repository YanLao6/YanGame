#include "SukunaSlash/SliceableWorldDestructionManager.h"

#include "Components/DecalComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/BodyInstance.h"
#include "SukunaSlash/MeshSliceSolver.h"
#include "SukunaSlash/SliceableBuildingActor.h"
#include "SukunaSlash/SliceableBuildingPieceActor.h"
#include "SukunaSlash/SliceableBuildingProfile.h"
#include "SukunaSlash/SliceableWorldProfile.h"
#include "Tasks/Task.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SliceableWorldDestructionManager)

DEFINE_LOG_CATEGORY_STATIC(LogSliceableWorldManager, Log, All);

namespace
{
	// 依据世界空间切面法线与前向方向，确保切面法线偏向正上方便于区分上下层建筑
	FVector MakeUpOrientedNormal(const FVector& RawNormal)
	{
		FVector Normal = RawNormal.GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			return FVector::UpVector;
		}
		if (Normal.Z < -0.05)
		{
			Normal = -Normal;
		}
		return Normal;
	}

	// 计算有界刀面与命中表面的真实 3D 交线方向作为斩痕延伸主轴
	FVector ComputeSurfaceSlashDir(const FWorldBoundedSlash& WorldSlash, const FVector& SurfaceNormal)
	{
		const FVector PlaneNormal = WorldSlash.PlaneNormal.GetSafeNormal();
		const FVector SafeSurfaceNormal = SurfaceNormal.GetSafeNormal();
		if (!PlaneNormal.IsNearlyZero() && !SafeSurfaceNormal.IsNearlyZero())
		{
			const FVector IntersectionDir = FVector::CrossProduct(PlaneNormal, SafeSurfaceNormal).GetSafeNormal();
			if (!IntersectionDir.IsNearlyZero())
			{
				return IntersectionDir;
			}
		}

		return FVector::CrossProduct(PlaneNormal, WorldSlash.CutForward.GetSafeNormal()).GetSafeNormal();
	}

	// 根据本次有界斩击实际刀面全宽计算斩痕贴图长度
	float ComputeScarLengthForSlash(const FWorldBoundedSlash& WorldSlash)
	{
		return FMath::Clamp(WorldSlash.HalfWidthCm * 2.0f, 120.0f, 3200.0f);
	}

	// 采集组件上当前可见的材质列表（合并 StaticMesh 默认槽与组件级 OverrideMaterials）
	void CollectEffectiveMaterials(const UStaticMeshComponent* StaticMeshComp, TArray<UMaterialInterface*>& OutMaterials)
	{
		OutMaterials.Reset();
		if (StaticMeshComp == nullptr)
		{
			return;
		}

		const UStaticMesh* StaticMesh = StaticMeshComp->GetStaticMesh();
		const int32 NumMats = FMath::Max(StaticMeshComp->GetNumMaterials(), (StaticMesh != nullptr) ? StaticMesh->GetStaticMaterials().Num() : 0);
		OutMaterials.Reserve(NumMats);
		for (int32 SlotIdx = 0; SlotIdx < NumMats; ++SlotIdx)
		{
			OutMaterials.Add(StaticMeshComp->GetMaterial(SlotIdx));
		}
	}

	// 计算单个静态网格在指定世界变换下的粗略世界空间 AABB
	FBox ComputeTransformedMeshWorldBounds(const UStaticMesh* StaticMesh, const FTransform& WorldTransform)
	{
		if (StaticMesh != nullptr)
		{
			const FBox LocalBox = StaticMesh->GetBoundingBox();
			if (LocalBox.IsValid)
			{
				return LocalBox.TransformBy(WorldTransform);
			}
		}

		// 无网格测试场景兜底：以实例中心生成紧凑探测盒
		const FVector Loc = WorldTransform.GetLocation();
		return FBox(Loc - FVector(1200.0, 1200.0, 200.0), Loc + FVector(1200.0, 1200.0, 200.0));
	}

	// 判断点 (X, Y) 是否落在带可选内缩边距的二维投影框内
	bool IsPointInFootprintXY(const FVector& Point, const FBox& FootprintBox, const double InsetCm)
	{
		double MinX = FootprintBox.Min.X + InsetCm;
		double MaxX = FootprintBox.Max.X - InsetCm;
		double MinY = FootprintBox.Min.Y + InsetCm;
		double MaxY = FootprintBox.Max.Y - InsetCm;

		if (MinX >= MaxX)
		{
			MinX = FootprintBox.Min.X;
			MaxX = FootprintBox.Max.X;
		}
		if (MinY >= MaxY)
		{
			MinY = FootprintBox.Min.Y;
			MaxY = FootprintBox.Max.Y;
		}

		return Point.X >= MinX && Point.X <= MaxX && Point.Y >= MinY && Point.Y <= MaxY;
	}
}

ASliceableWorldDestructionManager::ASliceableWorldDestructionManager(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicateMovement(false);

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("RootComponent"));
	SetRootComponent(Root);

	SliceableBuildingClass = ASliceableBuildingActor::StaticClass();
}

ASliceableWorldDestructionManager* ASliceableWorldDestructionManager::FindInWorld(const UWorld* World)
{
	if (World == nullptr)
	{
		return nullptr;
	}

	for (TActorIterator<ASliceableWorldDestructionManager> It(World); It; ++It)
	{
		ASliceableWorldDestructionManager* Candidate = *It;
		if (IsValid(Candidate))
		{
			return Candidate;
		}
	}

	return nullptr;
}

void ASliceableWorldDestructionManager::BeginPlay()
{
	Super::BeginPlay();

	DestructionLog.OwnerManager = this;

	if (!HasAuthority())
	{
		ReplayPendingClientEvents();
	}
}

void ASliceableWorldDestructionManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	InFlightTier1Targets.Reset();
	TrackedGlobalDynamicPieces.Reset();
	TrackedPromotedBuildings.Reset();

	for (UDecalComponent* Decal : ActiveScarDecals)
	{
		if (IsValid(Decal))
		{
			Decal->DestroyComponent();
		}
	}
	ActiveScarDecals.Reset();

	for (UDynamicMeshComponent* Stump : ActiveCosmeticStumps)
	{
		if (IsValid(Stump))
		{
			Stump->DestroyComponent();
		}
	}
	ActiveCosmeticStumps.Reset();

	for (FCosmeticFlyingVisual& Flying : ActiveCosmeticFlyingItems)
	{
		if (IsValid(Flying.MeshComp))
		{
			Flying.MeshComp->DestroyComponent();
		}
	}
	ActiveCosmeticFlyingItems.Reset();

	for (FCollapsingTowerVisual& Tower : ActiveCollapsingTowers)
	{
		for (UPrimitiveComponent* Comp : Tower.AttachedComponents)
		{
			if (IsValid(Comp))
			{
				Comp->DestroyComponent();
			}
		}
		if (IsValid(Tower.PivotRoot))
		{
			Tower.PivotRoot->DestroyComponent();
		}
	}
	ActiveCollapsingTowers.Reset();

	Super::EndPlay(EndPlayReason);
}

void ASliceableWorldDestructionManager::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	const float CosmeticGravity = (Profile != nullptr) ? Profile->CosmeticPropGravity : 980.0f;

	// 1. 推进 Tier 3 轻小街具与树木上半截飞散抛体动画
	for (int32 Index = ActiveCosmeticFlyingItems.Num() - 1; Index >= 0; --Index)
	{
		FCosmeticFlyingVisual& Item = ActiveCosmeticFlyingItems[Index];
		Item.RemainingLifeSeconds -= DeltaSeconds;

		if (!IsValid(Item.MeshComp) || Item.RemainingLifeSeconds <= 0.0f)
		{
			if (IsValid(Item.MeshComp))
			{
				Item.MeshComp->DestroyComponent();
			}
			ActiveCosmeticFlyingItems.RemoveAtSwap(Index);
			continue;
		}

		Item.Velocity.Z -= CosmeticGravity * DeltaSeconds;
		Item.MeshComp->AddWorldOffset(Item.Velocity * DeltaSeconds, /*bSweep=*/false);
		Item.MeshComp->AddWorldRotation(Item.AngularVelocity * DeltaSeconds, /*bSweep=*/false);

		const float LifeRatio = FMath::Clamp(Item.RemainingLifeSeconds / FMath::Max(Item.TotalLifeSeconds, 0.01f), 0.0f, 1.0f);
		if (LifeRatio < 0.25f)
		{
			const float FadeScale = FMath::Max(LifeRatio / 0.25f, 0.01f);
			Item.MeshComp->SetWorldScale3D(Item.BaseScale * FadeScale);
		}
	}

	// 2. 推进 Tier 2 摩天楼整段上层塔体错位滑落与倾覆坍塌演出
	for (int32 Index = ActiveCollapsingTowers.Num() - 1; Index >= 0; --Index)
	{
		FCollapsingTowerVisual& Tower = ActiveCollapsingTowers[Index];
		if (!IsValid(Tower.PivotRoot))
		{
			ActiveCollapsingTowers.RemoveAtSwap(Index);
			continue;
		}

		if (Tower.SlideDelayRemaining > 0.0f)
		{
			Tower.SlideDelayRemaining -= DeltaSeconds;
			continue;
		}

		Tower.ElapsedAfterSlide += DeltaSeconds;
		if (Tower.ElapsedAfterSlide >= Tower.TotalLifeSeconds)
		{
			for (UPrimitiveComponent* Comp : Tower.AttachedComponents)
			{
				if (IsValid(Comp))
				{
					Comp->DestroyComponent();
				}
			}
			Tower.PivotRoot->DestroyComponent();
			ActiveCollapsingTowers.RemoveAtSwap(Index);
			continue;
		}

		const float LifeRatio = FMath::Clamp(Tower.ElapsedAfterSlide / FMath::Max(Tower.TotalLifeSeconds, 0.1f), 0.0f, 1.0f);
		constexpr float PlanarSlidePhaseSeconds = 1.35f;

		if (Tower.ElapsedAfterSlide < PlanarSlidePhaseSeconds)
		{
			// 阶段一（纯切面错位滑移）：严格沿切平面错位滑出，绝不施加垂直重力以免向下穿模沉底
			Tower.PivotWorldLocation += Tower.SlideVelocity * DeltaSeconds;
			const float SlideAlpha = FMath::Clamp(Tower.ElapsedAfterSlide / PlanarSlidePhaseSeconds, 0.0f, 1.0f);
			Tower.CurrentTipAngleDeg = FMath::Lerp(0.0f, 14.0f, SlideAlpha * SlideAlpha);
		}
		else
		{
			// 阶段二（重心脱出后倾覆倒塌）：继续向滑出侧大幅倾覆至横卧落地，绝不在触地时卡死直立
			const float OverbalanceElapsed = Tower.ElapsedAfterSlide - PlanarSlidePhaseSeconds;
			const float TipSpeedDegPerSec = FMath::Lerp(18.0f, 44.0f, FMath::Clamp(OverbalanceElapsed / 1.8f, 0.0f, 1.0f));
			Tower.CurrentTipAngleDeg = FMath::Min(Tower.CurrentTipAngleDeg + TipSpeedDegPerSec * DeltaSeconds, 82.0f);

			if (!Tower.bHitGround)
			{
				Tower.SlideVelocity.Z -= Tower.GravityAccel * DeltaSeconds;
				const float HorizDamp = FMath::Max(1.0f - 0.65f * DeltaSeconds, 0.0f);
				Tower.SlideVelocity.X *= HorizDamp;
				Tower.SlideVelocity.Y *= HorizDamp;
				Tower.PivotWorldLocation += Tower.SlideVelocity * DeltaSeconds;

				if (Tower.PivotWorldLocation.Z <= Tower.GroundStopZ)
				{
					Tower.PivotWorldLocation.Z = Tower.GroundStopZ;
					Tower.SlideVelocity.Z = 0.0;
					Tower.bHitGround = true;
				}
			}
			else
			{
				// 触地倾覆期间保留轻微前滑阻尼，模拟巨型大楼倾倒砸地推进感
				const float GroundSlideDamp = FMath::Max(1.0f - 2.8f * DeltaSeconds, 0.0f);
				Tower.SlideVelocity.X *= GroundSlideDamp;
				Tower.SlideVelocity.Y *= GroundSlideDamp;
				Tower.PivotWorldLocation.X += Tower.SlideVelocity.X * DeltaSeconds;
				Tower.PivotWorldLocation.Y += Tower.SlideVelocity.Y * DeltaSeconds;
			}
		}

		// 寿命末段平滑缩容清理，取代直直沉入地底的穿帮感
		FVector CurrentScale = FVector::OneVector;
		if (LifeRatio > 0.85f)
		{
			const float FadeAlpha = FMath::Clamp((1.0f - LifeRatio) / 0.15f, 0.01f, 1.0f);
			CurrentScale = FVector(FadeAlpha);
		}

		const FQuat TipQuat(Tower.TipAxis, FMath::DegreesToRadians(Tower.CurrentTipAngleDeg));
		Tower.PivotRoot->SetWorldLocationAndRotation(Tower.PivotWorldLocation, TipQuat);
		Tower.PivotRoot->SetWorldScale3D(CurrentScale);
	}

	RefreshVisualTickEnabled();
}

void ASliceableWorldDestructionManager::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASliceableWorldDestructionManager, DestructionLog);
}

ESliceSurfaceTier ASliceableWorldDestructionManager::ClassifyHitComponent(
	const UPrimitiveComponent* HitComponent,
	const USliceableBuildingProfile*& OutProfileOverride) const
{
	OutProfileOverride = nullptr;
	if (HitComponent == nullptr)
	{
		return ESliceSurfaceTier::Ignore;
	}

	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	if (Profile == nullptr)
	{
		return ESliceSurfaceTier::Tier4_SurfaceScar;
	}

	const UStaticMeshComponent* StaticMeshComp = Cast<UStaticMeshComponent>(HitComponent);
	const UStaticMesh* StaticMesh = (StaticMeshComp != nullptr) ? StaticMeshComp->GetStaticMesh() : nullptr;
	const AActor* OwnerActor = HitComponent->GetOwner();
	const FString OwnerName = (OwnerActor != nullptr) ? OwnerActor->GetName() : FString();

	return Profile->ResolveSurfaceTier(StaticMesh, HitComponent->GetFName(), OwnerName, OutProfileOverride);
}

bool ASliceableWorldDestructionManager::HandleWorldComponentSlash(
	UPrimitiveComponent* HitComponent,
	const int32 InstanceIndex,
	const FWorldBoundedSlash& WorldSlash,
	const FVector& ImpactPoint,
	const FVector& ImpactNormal)
{
	if (!HasAuthority() || !IsValid(HitComponent))
	{
		return false;
	}

	const USliceableBuildingProfile* ProfileOverride = nullptr;
	const ESliceSurfaceTier Tier = ClassifyHitComponent(HitComponent, ProfileOverride);

	switch (Tier)
	{
	case ESliceSurfaceTier::Tier1_InteractiveSlice:
		return SubmitTier1LazySlice(HitComponent, InstanceIndex, WorldSlash, ImpactPoint, ImpactNormal, ProfileOverride);

	case ESliceSurfaceTier::Tier2_SkyscraperSection:
		return SubmitTier2SkyscraperSlash(HitComponent, InstanceIndex, WorldSlash, ImpactPoint, ImpactNormal, ProfileOverride);

	case ESliceSurfaceTier::Tier3_CosmeticProp:
		return SubmitTier3CosmeticPropSlash(HitComponent, InstanceIndex, WorldSlash);

	case ESliceSurfaceTier::Tier4_SurfaceScar:
	{
		const USliceableWorldProfile* Profile = GetEffectiveProfile();
		const FVector SlashDir = ComputeSurfaceSlashDir(WorldSlash, ImpactNormal);
		const float ScarLength = ComputeScarLengthForSlash(WorldSlash);
		const float ScarWidth = (Profile != nullptr) ? Profile->DefaultScarWidthCm : 42.0f;
		RecordSurfaceScar(ImpactPoint, ImpactNormal, SlashDir, ScarLength, ScarWidth);
		return true;
	}

	case ESliceSurfaceTier::Ignore:
	default:
		return false;
	}
}

void ASliceableWorldDestructionManager::RecordSurfaceScar(
	const FVector& ScarLocation,
	const FVector& SurfaceNormal,
	const FVector& SlashDirection,
	const float ScarLengthCm,
	const float ScarWidthCm)
{
	if (!HasAuthority())
	{
		return;
	}

	const FVector SafeNormal = SurfaceNormal.IsNearlyZero() ? FVector::UpVector : SurfaceNormal.GetSafeNormal();
	FVector ProjectedDir = (SlashDirection - SafeNormal * FVector::DotProduct(SlashDirection, SafeNormal)).GetSafeNormal();
	if (ProjectedDir.IsNearlyZero())
	{
		ProjectedDir = FVector::CrossProduct(SafeNormal, FMath::Abs(SafeNormal.Z) < 0.9 ? FVector::UpVector : FVector::RightVector).GetSafeNormal();
	}

	FWorldDestructionEventRecord& Record = AppendDestructionEvent(EWorldDestructionEventType::SurfaceScar);
	Record.WorldLocation = ScarLocation;
	Record.WorldNormal = SafeNormal;
	Record.WorldForward = ProjectedDir;
	Record.Param0 = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(ScarLengthCm), 20, 4000));
	Record.Param1 = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(ScarWidthCm), 5, 500));
	DestructionLog.MarkItemDirty(Record);
	ForceNetUpdate();

	if (GetNetMode() != NM_DedicatedServer)
	{
		SpawnPooledSlashScarDecal(Record);
	}
}

void ASliceableWorldDestructionManager::RegisterGlobalDynamicPiece(ASliceableBuildingPieceActor* PieceActor)
{
	if (!HasAuthority() || !IsValid(PieceActor))
	{
		return;
	}

	TrackedGlobalDynamicPieces.Add(PieceActor);
	EnforceGlobalDynamicPieceBudget();
}

void ASliceableWorldDestructionManager::RegisterPromotedBuilding(ASliceableBuildingActor* BuildingActor)
{
	if (!HasAuthority() || !IsValid(BuildingActor))
	{
		return;
	}

	TrackedPromotedBuildings.Add(BuildingActor);
	EnforceGlobalPromotedBuildingBudget();
}

void ASliceableWorldDestructionManager::NotifyDestructionLogUpdated()
{
	if (!HasAuthority())
	{
		ReplayPendingClientEvents();
	}
}

const USliceableWorldProfile* ASliceableWorldDestructionManager::GetEffectiveProfile() const
{
	if (IsValid(WorldProfile))
	{
		return WorldProfile;
	}
	return GetDefault<USliceableWorldProfile>();
}

bool ASliceableWorldDestructionManager::IsTargetHidden(const UPrimitiveComponent* TargetComp, const int32 InstanceIndex) const
{
	if (TargetComp == nullptr)
	{
		return false;
	}

	FTargetInstanceKey Key;
	Key.Component = const_cast<UPrimitiveComponent*>(TargetComp);
	Key.InstanceIndex = InstanceIndex;
	return HiddenSources.Contains(Key);
}

int32 ASliceableWorldDestructionManager::GetGlobalActiveDynamicPieceCount() const
{
	int32 Count = 0;
	for (const TWeakObjectPtr<ASliceableBuildingPieceActor>& WeakPiece : TrackedGlobalDynamicPieces)
	{
		if (const ASliceableBuildingPieceActor* Piece = WeakPiece.Get(); IsValid(Piece) && Piece->CanBeSliced())
		{
			++Count;
		}
	}
	return Count;
}

FWorldSliceTargetRef ASliceableWorldDestructionManager::MakeTargetRef(const UPrimitiveComponent* Component, const int32 InstanceIndex)
{
	FWorldSliceTargetRef Ref;
	if (Component != nullptr)
	{
		Ref.TargetActor = Component->GetOwner();
		Ref.ComponentName = Component->GetFName();
		Ref.InstanceIndex = InstanceIndex;
	}
	return Ref;
}

UPrimitiveComponent* ASliceableWorldDestructionManager::ResolveTargetComponent(const FWorldSliceTargetRef& TargetRef)
{
	if (!TargetRef.IsValid() || !IsValid(TargetRef.TargetActor))
	{
		return nullptr;
	}

	if (UPrimitiveComponent* FastFound = FindObjectFast<UPrimitiveComponent>(TargetRef.TargetActor, TargetRef.ComponentName))
	{
		return FastFound;
	}

	TInlineComponentArray<UPrimitiveComponent*> PrimComps;
	TargetRef.TargetActor->GetComponents<UPrimitiveComponent>(PrimComps);
	for (UPrimitiveComponent* Comp : PrimComps)
	{
		if (Comp != nullptr && Comp->GetFName() == TargetRef.ComponentName)
		{
			return Comp;
		}
	}

	return nullptr;
}

bool ASliceableWorldDestructionManager::HideSourceTarget(UPrimitiveComponent* TargetComp, const int32 InstanceIndex)
{
	if (!IsValid(TargetComp))
	{
		return false;
	}

	FTargetInstanceKey Key;
	Key.Component = TargetComp;
	Key.InstanceIndex = InstanceIndex;
	if (HiddenSources.Contains(Key))
	{
		return true;
	}

	if (UInstancedStaticMeshComponent* ISMComp = Cast<UInstancedStaticMeshComponent>(TargetComp))
	{
		if (InstanceIndex < 0 || InstanceIndex >= ISMComp->GetInstanceCount())
		{
			return false;
		}

		FTransform OriginalTM;
		if (!ISMComp->GetInstanceTransform(InstanceIndex, OriginalTM, /*bWorldSpace=*/true))
		{
			return false;
		}

		FHiddenSourceBackup Backup;
		Backup.OriginalWorldTransform = OriginalTM;
		Backup.bWasInstanced = true;
		HiddenSources.Add(Key, Backup);

		// 原地将缩放归零（保持 Location 不变触发 HISM O(1) 就地更新且绝不改变其他实例 Index）
		FTransform ZeroScaleTM = OriginalTM;
		ZeroScaleTM.SetScale3D(FVector::ZeroVector);
		ISMComp->UpdateInstanceTransform(InstanceIndex, ZeroScaleTM, /*bWorldSpace=*/true, /*bMarkRenderStateDirty=*/true, /*bTeleport=*/true);

		if (FBodyInstance* InstanceBody = ISMComp->GetBodyInstance(NAME_None, /*bGetWelded=*/true, InstanceIndex))
		{
			InstanceBody->SetCollisionEnabled(ECollisionEnabled::NoCollision, /*bUpdatePhysicsFilterData=*/true);
		}
		return true;
	}

	FHiddenSourceBackup Backup;
	Backup.OriginalWorldTransform = TargetComp->GetComponentTransform();
	Backup.OriginalCollision = TargetComp->GetCollisionEnabled();
	Backup.bWasInstanced = false;
	HiddenSources.Add(Key, Backup);

	TargetComp->SetHiddenInGame(true, false);
	TargetComp->SetVisibility(false, false);
	TargetComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	return true;
}

bool ASliceableWorldDestructionManager::RestoreSourceTarget(UPrimitiveComponent* TargetComp, const int32 InstanceIndex)
{
	if (!IsValid(TargetComp))
	{
		return false;
	}

	FTargetInstanceKey Key;
	Key.Component = TargetComp;
	Key.InstanceIndex = InstanceIndex;

	FHiddenSourceBackup Backup;
	if (!HiddenSources.RemoveAndCopyValue(Key, Backup))
	{
		return false;
	}

	if (Backup.bWasInstanced)
	{
		if (UInstancedStaticMeshComponent* ISMComp = Cast<UInstancedStaticMeshComponent>(TargetComp))
		{
			if (InstanceIndex >= 0 && InstanceIndex < ISMComp->GetInstanceCount())
			{
				ISMComp->UpdateInstanceTransform(InstanceIndex, Backup.OriginalWorldTransform, true, true, true);
				if (FBodyInstance* InstanceBody = ISMComp->GetBodyInstance(NAME_None, true, InstanceIndex))
				{
					InstanceBody->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics, true);
				}
			}
		}
		return true;
	}

	TargetComp->SetHiddenInGame(false, false);
	TargetComp->SetVisibility(true, false);
	TargetComp->SetCollisionEnabled(Backup.OriginalCollision);
	return true;
}

bool ASliceableWorldDestructionManager::ExtractTargetMeshAndTransform(
	const UPrimitiveComponent* TargetComp,
	const int32 InstanceIndex,
	const UStaticMesh*& OutStaticMesh,
	FTransform& OutWorldTransform,
	TArray<UMaterialInterface*>& OutMaterials)
{
	OutStaticMesh = nullptr;
	OutWorldTransform = FTransform::Identity;
	OutMaterials.Reset();

	const UStaticMeshComponent* StaticMeshComp = Cast<UStaticMeshComponent>(TargetComp);
	if (StaticMeshComp == nullptr)
	{
		return false;
	}

	OutStaticMesh = StaticMeshComp->GetStaticMesh();
	CollectEffectiveMaterials(StaticMeshComp, OutMaterials);

	if (const UInstancedStaticMeshComponent* ISMComp = Cast<UInstancedStaticMeshComponent>(StaticMeshComp))
	{
		if (InstanceIndex < 0 || InstanceIndex >= ISMComp->GetInstanceCount())
		{
			return false;
		}
		return ISMComp->GetInstanceTransform(InstanceIndex, OutWorldTransform, /*bWorldSpace=*/true);
	}

	OutWorldTransform = StaticMeshComp->GetComponentTransform();
	return true;
}

bool ASliceableWorldDestructionManager::SubmitTier1LazySlice(
	UPrimitiveComponent* HitComponent,
	const int32 InstanceIndex,
	const FWorldBoundedSlash& WorldSlash,
	const FVector& ImpactPoint,
	const FVector& ImpactNormal,
	const USliceableBuildingProfile* ProfileOverride)
{
	FTargetInstanceKey Key;
	Key.Component = HitComponent;
	Key.InstanceIndex = InstanceIndex;

	if (HiddenSources.Contains(Key) || InFlightTier1Targets.Contains(Key))
	{
		return false;
	}

	const UStaticMesh* SourceMesh = nullptr;
	FTransform WorldTransform = FTransform::Identity;
	TArray<UMaterialInterface*> OverrideMaterials;
	if (!ExtractTargetMeshAndTransform(HitComponent, InstanceIndex, SourceMesh, WorldTransform, OverrideMaterials) || SourceMesh == nullptr)
	{
		return false;
	}

	const USliceableWorldProfile* WorldProf = GetEffectiveProfile();
	const USliceableBuildingProfile* BuildingProf = (ProfileOverride != nullptr)
		? ProfileOverride
		: ((WorldProf != nullptr && WorldProf->Tier1BuildingProfile != nullptr)
			? WorldProf->Tier1BuildingProfile.Get()
			: GetDefault<USliceableBuildingProfile>());

	// 超出普通斩击尺寸上限的大型物体跳过网格试切与按需实体化，直接落斩痕贴图
	const FBox LocalMeshBounds = SourceMesh->GetBoundingBox();
	const FBox TargetWorldBounds = LocalMeshBounds.IsValid
		? LocalMeshBounds.TransformBy(WorldTransform)
		: HitComponent->Bounds.GetBox();
	if (WorldProf != nullptr && !WorldProf->IsTargetBoundsWithinSliceSizeLimit(TargetWorldBounds, WorldSlash))
	{
		UE_LOGF(LogSliceableWorldManager, Verbose,
			"Tier1 target '%ls' (MaxAxis=%.0fcm) exceeds MaxSliceableTargetSizeCm (%.0fcm); stamping surface scar.",
			*SourceMesh->GetName(),
			TargetWorldBounds.GetSize().GetMax(),
			WorldProf->MaxSliceableTargetSizeCm);
		const FVector SlashDir = ComputeSurfaceSlashDir(WorldSlash, ImpactNormal);
		RecordSurfaceScar(
			ImpactPoint,
			ImpactNormal,
			SlashDir,
			ComputeScarLengthForSlash(WorldSlash),
			WorldProf->DefaultScarWidthCm);
		return true;
	}

	// 若资产尚未开启 CPU Access，优雅降级留斩痕而不回退假方块
	if (!SourceMesh->bAllowCPUAccess)
	{
		UE_LOGF(LogSliceableWorldManager, Warning,
			"Tier1 target StaticMesh '%ls' lacks bAllowCPUAccess; falling back to surface scar.",
			*SourceMesh->GetName());
		const FVector SlashDir = ComputeSurfaceSlashDir(WorldSlash, ImpactNormal);
		RecordSurfaceScar(
			ImpactPoint,
			ImpactNormal,
			SlashDir,
			ComputeScarLengthForSlash(WorldSlash),
			(WorldProf != nullptr) ? WorldProf->DefaultScarWidthCm : 42.0f);
		return true;
	}

	FBoundedSliceRequest QuantizedRequest;
	if (!FMeshSliceSolver::TransformWorldSlashToLocalRequest(WorldSlash, WorldTransform, QuantizedRequest))
	{
		return false;
	}

	// 计算截面材质槽索引（紧接原网格材质数组末尾或复用已有槽）
	int32 CapMaterialID = OverrideMaterials.Num();
	if (BuildingProf != nullptr && BuildingProf->CutCapMaterial != nullptr)
	{
		const int32 ExistingIdx = OverrideMaterials.IndexOfByKey(BuildingProf->CutCapMaterial.Get());
		if (ExistingIdx != INDEX_NONE)
		{
			CapMaterialID = ExistingIdx;
		}
	}
	else
	{
		CapMaterialID = FMath::Max(OverrideMaterials.Num() - 1, 0);
	}

	const FMeshSliceSolverConfig SolverConfig = BuildingProf->BuildSolverConfig(CapMaterialID);

	if (!bUseAsyncProcessing)
	{
		UE::Geometry::FDynamicMesh3 BaseMesh;
		TArray<FSlicedPieceResult> Results;
		bool bCutOk = false;
		if (FMeshSliceSolver::BuildDynamicMeshFromStaticMesh(*SourceMesh, BaseMesh))
		{
			double VolumeCm3 = 0.0;
			FVector BoundsMin = FVector::ZeroVector;
			FVector BoundsMax = FVector::ZeroVector;
			FMeshSliceSolver::ComputeMeshMetrics(BaseMesh, VolumeCm3, BoundsMin, BoundsMax);
			const double RefBaseArea = FMath::Max(static_cast<double>(BoundsMax.X - BoundsMin.X) * static_cast<double>(BoundsMax.Y - BoundsMin.Y), 1.0);
			bCutOk = FMeshSliceSolver::ExecuteBoundedSlice(
				BaseMesh, /*SourceGeneration=*/0, /*bSourceIsAnchored=*/true, BoundsMin.Z, RefBaseArea, QuantizedRequest, SolverConfig, Results);
		}

		CompleteTier1DryRunSlice(
			HitComponent, InstanceIndex, SourceMesh, WorldTransform, OverrideMaterials, BuildingProf,
			QuantizedRequest, ImpactPoint, ImpactNormal, WorldSlash, bCutOk, MoveTemp(Results));
		return true;
	}

	// 实战模式：先在后台工作线程执行无损试切，仅在确认切穿时才于主线程隐藏原静态体并生成可再斩建筑
	InFlightTier1Targets.Add(Key);

	TWeakObjectPtr<ASliceableWorldDestructionManager> WeakManager(this);
	TWeakObjectPtr<UPrimitiveComponent> WeakComp(HitComponent);
	TWeakObjectPtr<const UStaticMesh> WeakMesh(SourceMesh);
	TWeakObjectPtr<const USliceableBuildingProfile> WeakProfile(BuildingProf);
	TArray<TWeakObjectPtr<UMaterialInterface>> WeakMaterials;
	WeakMaterials.Reserve(OverrideMaterials.Num());
	for (UMaterialInterface* Mat : OverrideMaterials)
	{
		WeakMaterials.Add(Mat);
	}

	UE::Tasks::Launch(
		UE_SOURCE_LOCATION,
		[WeakManager, WeakComp, InstanceIndex, WeakMesh, WorldTransform, WeakMaterials = MoveTemp(WeakMaterials), WeakProfile, QuantizedRequest, SolverConfig, ImpactPoint, ImpactNormal, WorldSlash]() mutable
		{
			TArray<FSlicedPieceResult> Results;
			bool bCutOk = false;

			if (const UStaticMesh* ValidMesh = WeakMesh.Get())
			{
				UE::Geometry::FDynamicMesh3 BaseMesh;
				if (FMeshSliceSolver::BuildDynamicMeshFromStaticMesh(*ValidMesh, BaseMesh))
				{
					double VolumeCm3 = 0.0;
					FVector BoundsMin = FVector::ZeroVector;
					FVector BoundsMax = FVector::ZeroVector;
					FMeshSliceSolver::ComputeMeshMetrics(BaseMesh, VolumeCm3, BoundsMin, BoundsMax);
					const double RefBaseArea = FMath::Max(static_cast<double>(BoundsMax.X - BoundsMin.X) * static_cast<double>(BoundsMax.Y - BoundsMin.Y), 1.0);
					bCutOk = FMeshSliceSolver::ExecuteBoundedSlice(
						BaseMesh, /*SourceGeneration=*/0, /*bSourceIsAnchored=*/true, BoundsMin.Z, RefBaseArea, QuantizedRequest, SolverConfig, Results);
				}
			}

			AsyncTask(ENamedThreads::GameThread, [WeakManager, WeakComp, InstanceIndex, WeakMesh, WorldTransform, WeakMaterials = MoveTemp(WeakMaterials), WeakProfile, QuantizedRequest, ImpactPoint, ImpactNormal, WorldSlash, bCutOk, Results = MoveTemp(Results)]() mutable
			{
				ASliceableWorldDestructionManager* Manager = WeakManager.Get();
				UPrimitiveComponent* Comp = WeakComp.Get();
				if (!IsValid(Manager))
				{
					return;
				}

				FTargetInstanceKey DoneKey;
				DoneKey.Component = Comp;
				DoneKey.InstanceIndex = InstanceIndex;
				Manager->InFlightTier1Targets.Remove(DoneKey);

				if (!IsValid(Comp))
				{
					return;
				}

				TArray<UMaterialInterface*> ResolvedMats;
				ResolvedMats.Reserve(WeakMaterials.Num());
				for (const TWeakObjectPtr<UMaterialInterface>& WeakMat : WeakMaterials)
				{
					ResolvedMats.Add(WeakMat.Get());
				}

				Manager->CompleteTier1DryRunSlice(
					Comp, InstanceIndex, WeakMesh.Get(), WorldTransform, ResolvedMats, WeakProfile.Get(),
					QuantizedRequest, ImpactPoint, ImpactNormal, WorldSlash, bCutOk, MoveTemp(Results));
			});
		},
		LowLevelTasks::ETaskPriority::BackgroundNormal);

	return true;
}

void ASliceableWorldDestructionManager::CompleteTier1DryRunSlice(
	UPrimitiveComponent* TargetComp,
	const int32 InstanceIndex,
	const UStaticMesh* SourceMesh,
	const FTransform& WorldTransform,
	const TArray<UMaterialInterface*>& OverrideMaterials,
	const USliceableBuildingProfile* Profile,
	const FBoundedSliceRequest& QuantizedRequest,
	const FVector& ImpactPoint,
	const FVector& ImpactNormal,
	const FWorldBoundedSlash& OriginalSlash,
	const bool bCutSucceeded,
	TArray<FSlicedPieceResult>&& Results)
{
	if (!HasAuthority() || !IsValid(TargetComp))
	{
		return;
	}

	if (IsTargetHidden(TargetComp, InstanceIndex))
	{
		return;
	}

	// 首刀未切穿：原静态体零损耗保持 Nanite 与原始碰撞，仅在刀口处留宿傩斩痕
	if (!bCutSucceeded || Results.Num() < 2 || SourceMesh == nullptr)
	{
		const USliceableWorldProfile* WorldProf = GetEffectiveProfile();
		const FVector SlashDir = ComputeSurfaceSlashDir(OriginalSlash, ImpactNormal);
		RecordSurfaceScar(
			ImpactPoint,
			ImpactNormal,
			SlashDir,
			ComputeScarLengthForSlash(OriginalSlash),
			(WorldProf != nullptr) ? WorldProf->DefaultScarWidthCm : 42.0f);
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	// 1. 服务端正式隐藏原静态体/实例并写入同步日志通知所有客户端同步隐藏
	HideSourceTarget(TargetComp, InstanceIndex);

	FWorldDestructionEventRecord& HideRecord = AppendDestructionEvent(EWorldDestructionEventType::HideSourceTarget);
	HideRecord.TargetRef = MakeTargetRef(TargetComp, InstanceIndex);
	HideRecord.WorldLocation = WorldTransform.GetLocation();
	DestructionLog.MarkItemDirty(HideRecord);
	ForceNetUpdate();

	// 2. 在原变换处按需实体化 ASliceableBuildingActor，并一步到位提交试切结果
	UClass* BuildingClass = (SliceableBuildingClass != nullptr) ? SliceableBuildingClass.Get() : ASliceableBuildingActor::StaticClass();
	ASliceableBuildingActor* PromotedBuilding = World->SpawnActorDeferred<ASliceableBuildingActor>(
		BuildingClass,
		WorldTransform,
		this,
		nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);

	if (!IsValid(PromotedBuilding))
	{
		RestoreSourceTarget(TargetComp, InstanceIndex);
		return;
	}

	PromotedBuilding->bUseAsyncSlicing = bUseAsyncProcessing;
	PromotedBuilding->SourceStaticMesh = const_cast<UStaticMesh*>(SourceMesh);
	PromotedBuilding->BuildingProfile = const_cast<USliceableBuildingProfile*>(Profile);
	PromotedBuilding->OverrideExteriorMaterials.Reset(OverrideMaterials.Num());
	for (UMaterialInterface* Mat : OverrideMaterials)
	{
		PromotedBuilding->OverrideExteriorMaterials.Add(Mat);
	}
	PromotedBuilding->FinishSpawning(WorldTransform);

	const bool bInitialized = PromotedBuilding->InitializeFromPromotedSlice(
		const_cast<UStaticMesh*>(SourceMesh),
		OverrideMaterials,
		const_cast<USliceableBuildingProfile*>(Profile),
		QuantizedRequest,
		MoveTemp(Results));

	if (!bInitialized)
	{
		PromotedBuilding->Destroy();
		RestoreSourceTarget(TargetComp, InstanceIndex);
		return;
	}

	RegisterPromotedBuilding(PromotedBuilding);

	UE_LOGF(LogSliceableWorldManager, Log,
		"Tier1 lazy-promoted '%ls' (Idx=%d) into %ls.",
		*TargetComp->GetName(), InstanceIndex, *PromotedBuilding->GetName());
}

bool ASliceableWorldDestructionManager::SubmitTier2SkyscraperSlash(
	UPrimitiveComponent* HitComponent,
	const int32 InstanceIndex,
	const FWorldBoundedSlash& WorldSlash,
	const FVector& ImpactPoint,
	const FVector& ImpactNormal,
	const USliceableBuildingProfile* ProfileOverride)
{
	if (!IsValid(HitComponent) || IsTargetHidden(HitComponent, InstanceIndex))
	{
		return false;
	}

	AActor* BuildingActor = HitComponent->GetOwner();
	if (!IsValid(BuildingActor))
	{
		return false;
	}

	const USliceableWorldProfile* WorldProf = GetEffectiveProfile();
	const FVector SlashDir = ComputeSurfaceSlashDir(WorldSlash, ImpactNormal);
	const float ScarLength = ComputeScarLengthForSlash(WorldSlash);
	const float ScarWidth = (WorldProf != nullptr) ? WorldProf->DefaultScarWidthCm : 42.0f;

	// 在建筑命中表面留下与本次斩击宽度一致的宿傩斩痕贴图
	RecordSurfaceScar(ImpactPoint, ImpactNormal, SlashDir, ScarLength, ScarWidth);

	if (!WorldSlash.bCanCollapseSkyscrapers)
	{
		UE_LOGF(LogSliceableWorldManager, Verbose,
			"Tier2 skyscraper '%ls' hit by standard slash; surface scar recorded without collapse.",
			*BuildingActor->GetName());
		return true;
	}

	// 具备整栋断塌权限的特殊技能：触发整段上层塔体沿真实切面错位滑落坍塌
	FWorldDestructionEventRecord& CollapseRecord = AppendDestructionEvent(EWorldDestructionEventType::SkyscraperCollapse);
	CollapseRecord.TargetRef = MakeTargetRef(HitComponent, InstanceIndex);
	CollapseRecord.WorldLocation = ImpactPoint;
	CollapseRecord.WorldNormal = MakeUpOrientedNormal(WorldSlash.PlaneNormal);
	CollapseRecord.WorldForward = WorldSlash.CutForward.GetSafeNormal();
	CollapseRecord.Param0 = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt((WorldProf != nullptr) ? WorldProf->SkyscraperCollapseSlideSpeed : 380.0f), 50, 4000));
	CollapseRecord.Param1 = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.HalfWidthCm), 100, 10000));
	DestructionLog.MarkItemDirty(CollapseRecord);
	ForceNetUpdate();

	ExecuteSkyscraperCollapseEvent(CollapseRecord, /*bIsFastForwardReplay=*/false);
	return true;
}

void ASliceableWorldDestructionManager::ExecuteSkyscraperCollapseEvent(
	const FWorldDestructionEventRecord& Record,
	const bool bIsFastForwardReplay)
{
	UPrimitiveComponent* HitComp = ResolveTargetComponent(Record.TargetRef);
	if (!IsValid(HitComp))
	{
		return;
	}

	AActor* BuildingActor = HitComp->GetOwner();
	if (!IsValid(BuildingActor))
	{
		return;
	}

	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	const double FootprintInset = (Profile != nullptr) ? static_cast<double>(Profile->SkyscraperColumnFootprintInsetCm) : 120.0;

	const FVector CutPoint = FVector(Record.WorldLocation);
	const FVector CutNormal = MakeUpOrientedNormal(FVector(Record.WorldNormal));
	const FVector CutForward = FVector(Record.WorldForward).GetSafeNormal();

	// 1. 确定被斩中塔楼列的世界水平投影框与切口基准高度；若命中的是扎根底座 SMC_Base，则保留底座并将切口对齐至底座顶面
	const UStaticMesh* HitMesh = nullptr;
	FTransform HitWorldTM = FTransform::Identity;
	TArray<UMaterialInterface*> HitMaterials;
	ExtractTargetMeshAndTransform(HitComp, Record.TargetRef.InstanceIndex, HitMesh, HitWorldTM, HitMaterials);

	const bool bHitBaseFoundation = !HitComp->IsA<UInstancedStaticMeshComponent>()
		&& HitComp->GetName().Contains(TEXT("Base"), ESearchCase::IgnoreCase);

	FBox CutFootprintBox = ComputeTransformedMeshWorldBounds(HitMesh, HitWorldTM);
	FVector EffectiveCutPoint = CutPoint;
	double HitFloorZ = HitWorldTM.GetLocation().Z;
	if (bHitBaseFoundation)
	{
		const FBox BaseBox = HitComp->Bounds.GetBox();
		if (BaseBox.IsValid)
		{
			CutFootprintBox = BaseBox;
			EffectiveCutPoint.Z = FMath::Max(EffectiveCutPoint.Z, BaseBox.Max.Z - 40.0);
			HitFloorZ = BaseBox.Max.Z - 80.0;
		}
	}

	// 2. 收集同栋摩天楼内位于该塔楼列且处于切口层及以上的所有 Struct / Glass 实例与屋顶组件
	struct FCollapsingISMGroup
	{
		TObjectPtr<UStaticMesh> StaticMesh = nullptr;
		TArray<TObjectPtr<UMaterialInterface>> Materials;
		TArray<FTransform> InstanceWorldTransforms;
	};

	TArray<FCollapsingISMGroup> CollapsingISMGroups;
	TArray<TPair<UStaticMesh*, FTransform>> CollapsingRoofMeshes;
	TArray<TArray<UMaterialInterface*>> CollapsingRoofMaterials;
	double LowestCollapsedZ = TNumericLimits<double>::Max();
	FBox CollapsedSectionFootprint(ForceInit);

	TInlineComponentArray<UStaticMeshComponent*> BuildingSMCs;
	BuildingActor->GetComponents<UStaticMeshComponent>(BuildingSMCs);

	for (UStaticMeshComponent* SMC : BuildingSMCs)
	{
		if (!IsValid(SMC))
		{
			continue;
		}

		// 隐藏阴影代理组件，防止大楼上半截塌落后地上仍残留完整塔楼影子
		if (SMC->GetName().Contains(TEXT("ShadowProxy"), ESearchCase::IgnoreCase))
		{
			HideSourceTarget(SMC, INDEX_NONE);
			continue;
		}

		// 扎根地基的 1-2F 底座永久保留在原地作为断楼残基，绝不连根拔起导致整楼沉底
		if (!SMC->IsA<UInstancedStaticMeshComponent>() && SMC->GetName().Contains(TEXT("Base"), ESearchCase::IgnoreCase))
		{
			continue;
		}

		if (UInstancedStaticMeshComponent* ISMComp = Cast<UInstancedStaticMeshComponent>(SMC))
		{
			const int32 NumInstances = ISMComp->GetInstanceCount();
			if (NumInstances <= 0)
			{
				continue;
			}

			const UStaticMesh* ISMStaticMesh = ISMComp->GetStaticMesh();
			TArray<UMaterialInterface*> ISMMats;
			CollectEffectiveMaterials(ISMComp, ISMMats);

			FCollapsingISMGroup Group;
			Group.StaticMesh = const_cast<UStaticMesh*>(ISMStaticMesh);
			for (UMaterialInterface* Mat : ISMMats)
			{
				Group.Materials.Add(Mat);
			}

			for (int32 Idx = 0; Idx < NumInstances; ++Idx)
			{
				if (IsTargetHidden(ISMComp, Idx))
				{
					continue;
				}

				FTransform InstTM;
				if (!ISMComp->GetInstanceTransform(Idx, InstTM, /*bWorldSpace=*/true))
				{
					continue;
				}

				const FBox InstBox = ComputeTransformedMeshWorldBounds(ISMStaticMesh, InstTM);
				const FVector InstCenter = InstBox.GetCenter();
				const bool bIsExactHit = (ISMComp == HitComp && Idx == Record.TargetRef.InstanceIndex);

				if (!bIsExactHit && !IsPointInFootprintXY(InstCenter, CutFootprintBox, FootprintInset))
				{
					continue;
				}

				const double SignedPlaneDist = FVector::DotProduct(InstCenter - EffectiveCutPoint, CutNormal);
				const bool bAboveCutPlane = (SignedPlaneDist >= -120.0) || (InstTM.GetLocation().Z >= HitFloorZ - 40.0);
				if (!bIsExactHit && !bAboveCutPlane)
				{
					continue;
				}

				HideSourceTarget(ISMComp, Idx);
				Group.InstanceWorldTransforms.Add(InstTM);
				LowestCollapsedZ = FMath::Min(LowestCollapsedZ, InstBox.Min.Z);
				CollapsedSectionFootprint += InstBox;
			}

			if (!Group.InstanceWorldTransforms.IsEmpty())
			{
				CollapsingISMGroups.Add(MoveTemp(Group));
			}
			continue;
		}

		// 非实例化组件（如 SMC_Roof / SMC_RoofNorth）
		if (IsTargetHidden(SMC, INDEX_NONE))
		{
			continue;
		}

		const FBox CompBox = SMC->Bounds.GetBox();
		const FVector CompCenter = CompBox.GetCenter();
		const bool bIsExactHit = (SMC == HitComp);

		if (!bIsExactHit && !IsPointInFootprintXY(CompCenter, CutFootprintBox, FootprintInset))
		{
			continue;
		}

		const double SignedPlaneDist = FVector::DotProduct(CompCenter - EffectiveCutPoint, CutNormal);
		const bool bAboveCutPlane = (SignedPlaneDist >= -120.0) || (SMC->GetComponentLocation().Z >= HitFloorZ - 40.0);
		if (!bIsExactHit && !bAboveCutPlane)
		{
			continue;
		}

		HideSourceTarget(SMC, INDEX_NONE);
		if (SMC->GetStaticMesh() != nullptr)
		{
			CollapsingRoofMeshes.Add(TPair<UStaticMesh*, FTransform>(SMC->GetStaticMesh(), SMC->GetComponentTransform()));
			TArray<UMaterialInterface*> RoofMats;
			CollectEffectiveMaterials(SMC, RoofMats);
			CollapsingRoofMaterials.Add(MoveTemp(RoofMats));
			LowestCollapsedZ = FMath::Min(LowestCollapsedZ, CompBox.Min.Z);
			CollapsedSectionFootprint += CompBox;
		}
	}

	// 3. 联动收拢位于被切掉屋顶之上的屋顶 PCG 空调/排风设备实例，避免屋顶设备浮空
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* CandidateActor = *It;
			if (!IsValid(CandidateActor) || CandidateActor == BuildingActor || CandidateActor == this)
			{
				continue;
			}
			if (!CandidateActor->GetName().Contains(TEXT("Roof"), ESearchCase::IgnoreCase))
			{
				continue;
			}

			TInlineComponentArray<UInstancedStaticMeshComponent*> RoofISMs;
			CandidateActor->GetComponents<UInstancedStaticMeshComponent>(RoofISMs);
			for (UInstancedStaticMeshComponent* RoofISM : RoofISMs)
			{
				if (!IsValid(RoofISM))
				{
					continue;
				}
				const int32 NumInst = RoofISM->GetInstanceCount();
				const UStaticMesh* RoofItemMesh = RoofISM->GetStaticMesh();
				TArray<UMaterialInterface*> RoofItemMats;
				CollectEffectiveMaterials(RoofISM, RoofItemMats);

				FCollapsingISMGroup RoofGroup;
				RoofGroup.StaticMesh = const_cast<UStaticMesh*>(RoofItemMesh);
				for (UMaterialInterface* Mat : RoofItemMats)
				{
					RoofGroup.Materials.Add(Mat);
				}

				for (int32 Idx = 0; Idx < NumInst; ++Idx)
				{
					if (IsTargetHidden(RoofISM, Idx))
					{
						continue;
					}
					FTransform InstTM;
					if (!RoofISM->GetInstanceTransform(Idx, InstTM, true))
					{
						continue;
					}
					const FVector InstLoc = InstTM.GetLocation();
					if (InstLoc.Z >= HitFloorZ && IsPointInFootprintXY(InstLoc, CutFootprintBox, 0.0))
					{
						HideSourceTarget(RoofISM, Idx);
						RoofGroup.InstanceWorldTransforms.Add(InstTM);
					}
				}

				if (!RoofGroup.InstanceWorldTransforms.IsEmpty())
				{
					CollapsingISMGroups.Add(MoveTemp(RoofGroup));
				}
			}
		}
	}

	if (CollapsingISMGroups.IsEmpty() && CollapsingRoofMeshes.IsEmpty())
	{
		return;
	}

	// 晚加入快进重放或无头 DedicatedServer 跳过视觉滑落动画
	if (bIsFastForwardReplay || GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	// 4. 构建复用原始实例化网格的轻量化上层滑落坍塌体，并在上下断口贴合钢筋混凝土切面盖板
	USceneComponent* PivotRoot = NewObject<USceneComponent>(this);
	if (PivotRoot == nullptr)
	{
		return;
	}

	const FBox ActiveFootprint = CollapsedSectionFootprint.IsValid ? CollapsedSectionFootprint : CutFootprintBox;
	const double PivotZ = (LowestCollapsedZ < TNumericLimits<double>::Max() * 0.5) ? LowestCollapsedZ : EffectiveCutPoint.Z;
	const FVector PivotWorldLoc(ActiveFootprint.GetCenter().X, ActiveFootprint.GetCenter().Y, PivotZ);
	PivotRoot->SetMobility(EComponentMobility::Movable);
	PivotRoot->SetWorldLocationAndRotation(PivotWorldLoc, FQuat::Identity);
	PivotRoot->RegisterComponent();

	const FTransform PivotWorldTM(FQuat::Identity, PivotWorldLoc);
	FCollapsingTowerVisual& TowerVisual = ActiveCollapsingTowers.Emplace_GetRef();
	TowerVisual.PivotRoot = PivotRoot;
	TowerVisual.PivotWorldLocation = PivotWorldLoc;

	// 在残楼顶面与滑落塔体底面生成钢筋混凝土断面盖板，使错位滑出瞬间清晰呈现劈开剖面
	UMaterialInterface* CapMat = nullptr;
	if (Profile != nullptr)
	{
		if (Profile->Tier2BuildingProfile != nullptr && Profile->Tier2BuildingProfile->CutCapMaterial != nullptr)
		{
			CapMat = Profile->Tier2BuildingProfile->CutCapMaterial;
		}
		else if (Profile->Tier1BuildingProfile != nullptr)
		{
			CapMat = Profile->Tier1BuildingProfile->CutCapMaterial;
		}
	}

	const FVector FootprintExtent = ActiveFootprint.GetExtent();
	if (CapMat != nullptr && FootprintExtent.X > 100.0 && FootprintExtent.Y > 100.0)
	{
		const FVector CapHalfExtents(FMath::Min(FootprintExtent.X * 0.94, 4800.0), FMath::Min(FootprintExtent.Y * 0.94, 4800.0), 22.0);
		TArray<UMaterialInterface*> CapMats;
		CapMats.Add(CapMat);

		if (UDynamicMeshComponent* LowerCapComp = NewObject<UDynamicMeshComponent>(this))
		{
			UE::Geometry::FDynamicMesh3 LowerCapMesh;
			FMeshSliceSolver::BuildBoxMesh(CapHalfExtents, 0, LowerCapMesh);
			LowerCapComp->SetMobility(EComponentMobility::Movable);
			LowerCapComp->bDisableCollision = true;
			LowerCapComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			LowerCapComp->ConfigureMaterialSet(CapMats, true);
			LowerCapComp->SetMesh(MoveTemp(LowerCapMesh));
			LowerCapComp->SetWorldLocation(PivotWorldLoc - FVector(0.0, 0.0, 22.0));
			LowerCapComp->RegisterComponent();
			ActiveCosmeticStumps.Add(LowerCapComp);
		}

		if (UDynamicMeshComponent* UpperCapComp = NewObject<UDynamicMeshComponent>(this))
		{
			UE::Geometry::FDynamicMesh3 UpperCapMesh;
			FMeshSliceSolver::BuildBoxMesh(CapHalfExtents, 0, UpperCapMesh);
			UpperCapComp->SetMobility(EComponentMobility::Movable);
			UpperCapComp->bDisableCollision = true;
			UpperCapComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			UpperCapComp->ConfigureMaterialSet(CapMats, true);
			UpperCapComp->SetMesh(MoveTemp(UpperCapMesh));
			UpperCapComp->AttachToComponent(PivotRoot, FAttachmentTransformRules::KeepRelativeTransform);
			UpperCapComp->SetRelativeLocation(FVector(0.0, 0.0, 22.0));
			UpperCapComp->RegisterComponent();
			TowerVisual.AttachedComponents.Add(UpperCapComp);
		}
	}

	for (const FCollapsingISMGroup& Group : CollapsingISMGroups)
	{
		if (Group.StaticMesh == nullptr || Group.InstanceWorldTransforms.IsEmpty())
		{
			continue;
		}

		UInstancedStaticMeshComponent* VisualISM = NewObject<UInstancedStaticMeshComponent>(this);
		if (VisualISM == nullptr)
		{
			continue;
		}

		VisualISM->SetMobility(EComponentMobility::Movable);
		VisualISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		VisualISM->SetGenerateOverlapEvents(false);
		VisualISM->SetStaticMesh(Group.StaticMesh);
		for (int32 SlotIdx = 0; SlotIdx < Group.Materials.Num(); ++SlotIdx)
		{
			if (Group.Materials[SlotIdx] != nullptr)
			{
				VisualISM->SetMaterial(SlotIdx, Group.Materials[SlotIdx]);
			}
		}
		VisualISM->AttachToComponent(PivotRoot, FAttachmentTransformRules::KeepRelativeTransform);
		VisualISM->RegisterComponent();

		for (const FTransform& WorldInstTM : Group.InstanceWorldTransforms)
		{
			const FTransform RelTM = WorldInstTM.GetRelativeTransform(PivotWorldTM);
			VisualISM->AddInstance(RelTM, /*bWorldSpace=*/false);
		}
		TowerVisual.AttachedComponents.Add(VisualISM);
	}

	for (int32 RoofIdx = 0; RoofIdx < CollapsingRoofMeshes.Num(); ++RoofIdx)
	{
		UStaticMesh* RoofMesh = CollapsingRoofMeshes[RoofIdx].Key;
		if (RoofMesh == nullptr)
		{
			continue;
		}

		UStaticMeshComponent* VisualRoof = NewObject<UStaticMeshComponent>(this);
		if (VisualRoof == nullptr)
		{
			continue;
		}

		VisualRoof->SetMobility(EComponentMobility::Movable);
		VisualRoof->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		VisualRoof->SetGenerateOverlapEvents(false);
		VisualRoof->SetStaticMesh(RoofMesh);
		if (CollapsingRoofMaterials.IsValidIndex(RoofIdx))
		{
			for (int32 SlotIdx = 0; SlotIdx < CollapsingRoofMaterials[RoofIdx].Num(); ++SlotIdx)
			{
				if (CollapsingRoofMaterials[RoofIdx][SlotIdx] != nullptr)
				{
					VisualRoof->SetMaterial(SlotIdx, CollapsingRoofMaterials[RoofIdx][SlotIdx]);
				}
			}
		}
		VisualRoof->AttachToComponent(PivotRoot, FAttachmentTransformRules::KeepRelativeTransform);
		VisualRoof->SetRelativeTransform(CollapsingRoofMeshes[RoofIdx].Value.GetRelativeTransform(PivotWorldTM));
		VisualRoof->RegisterComponent();
		TowerVisual.AttachedComponents.Add(VisualRoof);
	}

	// 计算纯切面水平/顺坡错位滑出方向（保证水平错位分量占主导，绝不向下穿模直坠）
	FVector SlideDir = (CutForward - CutNormal * FVector::DotProduct(CutForward, CutNormal)).GetSafeNormal();
	FVector HorizDir(SlideDir.X, SlideDir.Y, 0.0);
	if (HorizDir.IsNearlyZero())
	{
		HorizDir = FVector(CutForward.X, CutForward.Y, 0.0);
	}
	if (HorizDir.IsNearlyZero())
	{
		HorizDir = FVector::ForwardVector;
	}
	HorizDir.Normalize();

	// 仅在切面本身有显著倾斜时保留温和的顺坡 Z 分量，且限制最大俯角避免插进残楼
	const FVector SlopeDown = (FVector::DownVector - CutNormal * FVector::DotProduct(FVector::DownVector, CutNormal));
	if (SlopeDown.SizeSquared() > 0.06)
	{
		const FVector SlopeUnit = SlopeDown.GetSafeNormal();
		SlideDir = FVector(HorizDir.X * 0.6 + SlopeUnit.X * 0.4, HorizDir.Y * 0.6 + SlopeUnit.Y * 0.4, FMath::Clamp(SlopeUnit.Z * 0.45, -0.35, 0.0)).GetSafeNormal();
	}
	else
	{
		SlideDir = HorizDir;
	}

	// 针对 50~70m 宽的摩天楼放大水平错位滑出速度（~15~18m/s），让整段塔体清晰地横向错位滑出后再失衡倾倒
	const float BaseParamSpeed = static_cast<float>(FMath::Max<uint16>(Record.Param0, 200));
	const float EffectiveSlideSpeed = FMath::Max(BaseParamSpeed * 3.8f, 1550.0f);
	TowerVisual.SlideVelocity = SlideDir * EffectiveSlideSpeed;
	TowerVisual.TipAxis = FVector::CrossProduct(FVector::UpVector, FVector(SlideDir.X, SlideDir.Y, 0.0).GetSafeNormal()).GetSafeNormal();
	if (TowerVisual.TipAxis.IsNearlyZero())
	{
		TowerVisual.TipAxis = FVector::RightVector;
	}
	TowerVisual.GravityAccel = (Profile != nullptr) ? Profile->SkyscraperCollapseGravity : 680.0f;
	TowerVisual.SlideDelayRemaining = (Profile != nullptr) ? Profile->SkyscraperSlideDelaySeconds : 0.12f;
	TowerVisual.TotalLifeSeconds = (Profile != nullptr) ? Profile->SkyscraperCollapseLifeSpanSeconds : 11.0f;

	// 停地高度保留塔体半宽支撑垫高且绝不高于切口初始高度，确保横倒下来的摩天楼卧在地面上且无跳变
	const double TowerHalfSpan = FMath::Min(FootprintExtent.X, FootprintExtent.Y);
	const double SafeGroundRestOffset = FMath::Clamp(TowerHalfSpan * 0.35, 350.0, 1200.0);
	TowerVisual.GroundStopZ = static_cast<float>(FMath::Min(PivotZ, BuildingActor->GetActorLocation().Z + SafeGroundRestOffset));

	RefreshVisualTickEnabled();

	UE_LOGF(LogSliceableWorldManager, Log,
		"Tier2 skyscraper '%ls' collapsed %d ISM groups + %d roof meshes at Z=%.0f (SlideSpeed=%.0f, GroundStopZ=%.0f).",
		*BuildingActor->GetName(), CollapsingISMGroups.Num(), CollapsingRoofMeshes.Num(), PivotZ, EffectiveSlideSpeed, TowerVisual.GroundStopZ);
}

bool ASliceableWorldDestructionManager::SubmitTier3CosmeticPropSlash(
	UPrimitiveComponent* HitComponent,
	const int32 InstanceIndex,
	const FWorldBoundedSlash& WorldSlash)
{
	if (!IsValid(HitComponent) || IsTargetHidden(HitComponent, InstanceIndex))
	{
		return false;
	}

	// 1. 服务端立即隐藏原街具/树木实例（零缩放原地隐藏，索引稳定）
	if (!HideSourceTarget(HitComponent, InstanceIndex))
	{
		return false;
	}

	// 2. 写入约 36B 的确定性轻小劈砍事件同步至所有客户端
	FWorldDestructionEventRecord& SplitRecord = AppendDestructionEvent(EWorldDestructionEventType::CosmeticPropSplit);
	SplitRecord.TargetRef = MakeTargetRef(HitComponent, InstanceIndex);
	SplitRecord.WorldLocation = WorldSlash.CutOrigin;
	SplitRecord.WorldNormal = MakeUpOrientedNormal(WorldSlash.PlaneNormal);
	SplitRecord.WorldForward = WorldSlash.CutForward.GetSafeNormal();
	SplitRecord.Param0 = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.ShearSlideSpeed), 0, 5000));
	SplitRecord.Param1 = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(WorldSlash.SeparationSpeed), 0, 5000));
	DestructionLog.MarkItemDirty(SplitRecord);
	ForceNetUpdate();

	if (GetNetMode() != NM_DedicatedServer)
	{
		ExecuteCosmeticPropSplitEvent(SplitRecord, /*bIsFastForwardReplay=*/false);
	}

	return true;
}

void ASliceableWorldDestructionManager::ExecuteCosmeticPropSplitEvent(
	const FWorldDestructionEventRecord& Record,
	const bool bIsFastForwardReplay)
{
	UPrimitiveComponent* TargetComp = ResolveTargetComponent(Record.TargetRef);
	if (!IsValid(TargetComp))
	{
		return;
	}

	const UStaticMesh* SourceMesh = nullptr;
	FTransform WorldTransform = FTransform::Identity;
	TArray<UMaterialInterface*> Materials;

	// 注意：服务端在调用本方法前可能已隐藏并把 ISM 缩放归零，优先从 HiddenSources 取回原始世界变换
	FTargetInstanceKey Key;
	Key.Component = TargetComp;
	Key.InstanceIndex = Record.TargetRef.InstanceIndex;
	const FHiddenSourceBackup* ExistingBackup = HiddenSources.Find(Key);

	if (const UStaticMeshComponent* StaticMeshComp = Cast<UStaticMeshComponent>(TargetComp))
	{
		SourceMesh = StaticMeshComp->GetStaticMesh();
		CollectEffectiveMaterials(StaticMeshComp, Materials);
	}

	if (ExistingBackup != nullptr)
	{
		WorldTransform = ExistingBackup->OriginalWorldTransform;
	}
	else
	{
		if (!ExtractTargetMeshAndTransform(TargetComp, Record.TargetRef.InstanceIndex, SourceMesh, WorldTransform, Materials))
		{
			return;
		}
		HideSourceTarget(TargetComp, Record.TargetRef.InstanceIndex);
	}

	if (GetNetMode() == NM_DedicatedServer || SourceMesh == nullptr)
	{
		return;
	}

	// 若未开启 CPU Access，兜底整块翻滚飞散（不让玩家砍中毫无反应）
	if (!SourceMesh->bAllowCPUAccess)
	{
		if (bIsFastForwardReplay)
		{
			return;
		}
		UStaticMeshComponent* FallbackFlyComp = NewObject<UStaticMeshComponent>(this);
		if (FallbackFlyComp != nullptr)
		{
			FallbackFlyComp->SetMobility(EComponentMobility::Movable);
			FallbackFlyComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			FallbackFlyComp->SetStaticMesh(const_cast<UStaticMesh*>(SourceMesh));
			for (int32 SlotIdx = 0; SlotIdx < Materials.Num(); ++SlotIdx)
			{
				if (Materials[SlotIdx] != nullptr)
				{
					FallbackFlyComp->SetMaterial(SlotIdx, Materials[SlotIdx]);
				}
			}
			FallbackFlyComp->SetWorldTransform(WorldTransform);
			FallbackFlyComp->RegisterComponent();
			FallbackFlyComp->DestroyComponent();
		}
		return;
	}

	FWorldBoundedSlash TempSlash;
	TempSlash.CutOrigin = FVector(Record.WorldLocation);
	TempSlash.PlaneNormal = FVector(Record.WorldNormal);
	TempSlash.CutForward = FVector(Record.WorldForward);
	TempSlash.HalfWidthCm = 1000.0f;
	TempSlash.DepthCm = 1000.0f;

	FBoundedSliceRequest LocalRequest;
	if (!FMeshSliceSolver::TransformWorldSlashToLocalRequest(TempSlash, WorldTransform, LocalRequest))
	{
		return;
	}

	if (!bUseAsyncProcessing)
	{
		UE::Geometry::FDynamicMesh3 BaseMesh;
		FCosmeticSplitResult SplitResult;
		if (FMeshSliceSolver::BuildDynamicMeshFromStaticMesh(*SourceMesh, BaseMesh)
			&& FMeshSliceSolver::ExecuteCosmeticPlaneSplit(BaseMesh, LocalRequest, /*AnchorHeightCm=*/35.0, SplitResult))
		{
			CommitCosmeticSplitVisuals(WorldTransform, Record, Materials, bIsFastForwardReplay, MoveTemp(SplitResult));
		}
		return;
	}

	TWeakObjectPtr<ASliceableWorldDestructionManager> WeakManager(this);
	TWeakObjectPtr<const UStaticMesh> WeakMesh(SourceMesh);
	TArray<TWeakObjectPtr<UMaterialInterface>> WeakMaterials;
	WeakMaterials.Reserve(Materials.Num());
	for (UMaterialInterface* Mat : Materials)
	{
		WeakMaterials.Add(Mat);
	}

	UE::Tasks::Launch(
		UE_SOURCE_LOCATION,
		[WeakManager, WeakMesh, WorldTransform, Record, LocalRequest, WeakMaterials = MoveTemp(WeakMaterials), bIsFastForwardReplay]() mutable
		{
			FCosmeticSplitResult SplitResult;
			bool bOk = false;

			if (const UStaticMesh* ValidMesh = WeakMesh.Get())
			{
				UE::Geometry::FDynamicMesh3 BaseMesh;
				if (FMeshSliceSolver::BuildDynamicMeshFromStaticMesh(*ValidMesh, BaseMesh))
				{
					bOk = FMeshSliceSolver::ExecuteCosmeticPlaneSplit(BaseMesh, LocalRequest, /*AnchorHeightCm=*/35.0, SplitResult);
				}
			}

			if (!bOk)
			{
				return;
			}

			AsyncTask(ENamedThreads::GameThread, [WeakManager, WorldTransform, Record, WeakMaterials = MoveTemp(WeakMaterials), bIsFastForwardReplay, SplitResult = MoveTemp(SplitResult)]() mutable
			{
				ASliceableWorldDestructionManager* Manager = WeakManager.Get();
				if (!IsValid(Manager))
				{
					return;
				}

				TArray<UMaterialInterface*> ResolvedMats;
				ResolvedMats.Reserve(WeakMaterials.Num());
				for (const TWeakObjectPtr<UMaterialInterface>& WeakMat : WeakMaterials)
				{
					ResolvedMats.Add(WeakMat.Get());
				}

				Manager->CommitCosmeticSplitVisuals(WorldTransform, Record, ResolvedMats, bIsFastForwardReplay, MoveTemp(SplitResult));
			});
		},
		LowLevelTasks::ETaskPriority::BackgroundNormal);
}

void ASliceableWorldDestructionManager::CommitCosmeticSplitVisuals(
	const FTransform& SourceWorldTransform,
	const FWorldDestructionEventRecord& Record,
	const TArray<UMaterialInterface*>& Materials,
	const bool bIsFastForwardReplay,
	FCosmeticSplitResult&& SplitResult)
{
	// 1. 留在原地的底部残桩（树桩 / 灯柱底座 / 断栏杆底座）
	if (SplitResult.bHasStump && SplitResult.StumpMesh.TriangleCount() > 0)
	{
		if (UDynamicMeshComponent* StumpComp = NewObject<UDynamicMeshComponent>(this))
		{
			StumpComp->SetMobility(EComponentMobility::Movable);
			StumpComp->bDisableCollision = true;
			StumpComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			StumpComp->SetGenerateOverlapEvents(false);
			StumpComp->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
			StumpComp->ConfigureMaterialSet(Materials, true);
			StumpComp->SetMesh(MoveTemp(SplitResult.StumpMesh));
			StumpComp->SetWorldTransform(SourceWorldTransform);
			StumpComp->RegisterComponent();
			ActiveCosmeticStumps.Add(StumpComp);
		}
	}

	// 2. 沿刀面倾角飞散的上半截（JIP 快进重放时跳过一次性飞散演出）
	if (!bIsFastForwardReplay && SplitResult.bHasFlying && SplitResult.FlyingMesh.TriangleCount() > 0)
	{
		if (UDynamicMeshComponent* FlyingComp = NewObject<UDynamicMeshComponent>(this))
		{
			FlyingComp->SetMobility(EComponentMobility::Movable);
			FlyingComp->bDisableCollision = true;
			FlyingComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			FlyingComp->SetGenerateOverlapEvents(false);
			FlyingComp->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);

			const UE::Math::TVector<double> CenterOffset(
				SplitResult.FlyingLocalCenter.X,
				SplitResult.FlyingLocalCenter.Y,
				SplitResult.FlyingLocalCenter.Z);
			for (const int32 VID : SplitResult.FlyingMesh.VertexIndicesItr())
			{
				SplitResult.FlyingMesh.SetVertex(VID, SplitResult.FlyingMesh.GetVertex(VID) - CenterOffset);
			}

			FTransform FlyingWorldTM = SourceWorldTransform;
			FlyingWorldTM.SetTranslation(SourceWorldTransform.TransformPosition(SplitResult.FlyingLocalCenter));

			FlyingComp->ConfigureMaterialSet(Materials, true);
			FlyingComp->SetMesh(MoveTemp(SplitResult.FlyingMesh));
			FlyingComp->SetWorldTransform(FlyingWorldTM);
			FlyingComp->RegisterComponent();

			const USliceableWorldProfile* Profile = GetEffectiveProfile();
			const float ScatterSpeed = (Profile != nullptr) ? Profile->CosmeticPropScatterSpeed : 320.0f;
			const float LifeSpan = (Profile != nullptr) ? Profile->CosmeticPropFlyingLifeSpanSeconds : 3.2f;

			const FVector CutNormal = FVector(Record.WorldNormal).GetSafeNormal();
			const FVector CutForward = FVector(Record.WorldForward).GetSafeNormal();

			FCosmeticFlyingVisual& Entry = ActiveCosmeticFlyingItems.Emplace_GetRef();
			Entry.MeshComp = FlyingComp;
			Entry.BaseScale = SourceWorldTransform.GetScale3D();
			Entry.Velocity = CutForward * ScatterSpeed + CutNormal * (ScatterSpeed * 0.55f) + FVector::UpVector * (ScatterSpeed * 0.45f);
			Entry.AngularVelocity = FRotator(160.0, 110.0, -135.0);
			Entry.RemainingLifeSeconds = LifeSpan;
			Entry.TotalLifeSeconds = LifeSpan;
		}
	}

	EnforceCosmeticVisualBudgets();
	RefreshVisualTickEnabled();
}

void ASliceableWorldDestructionManager::SpawnPooledSlashScarDecal(const FWorldDestructionEventRecord& Record)
{
	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	const int32 MaxScars = (Profile != nullptr) ? FMath::Max(Profile->MaxActiveSlashScars, 1) : 128;
	const float ProjectionDepth = (Profile != nullptr) ? Profile->DefaultScarProjectionDepthCm : 90.0f;
	UMaterialInterface* ScarMat = (Profile != nullptr) ? Profile->SlashScarDecalMaterial.Get() : nullptr;

	UDecalComponent* DecalComp = nullptr;
	if (ActiveScarDecals.Num() < MaxScars)
	{
		DecalComp = NewObject<UDecalComponent>(this);
		if (DecalComp == nullptr)
		{
			return;
		}
		DecalComp->RegisterComponent();
		ActiveScarDecals.Add(DecalComp);
	}
	else
	{
		const int32 ReuseIdx = NextScarPoolIndex % ActiveScarDecals.Num();
		NextScarPoolIndex = (NextScarPoolIndex + 1) % ActiveScarDecals.Num();
		DecalComp = ActiveScarDecals[ReuseIdx];
		if (!IsValid(DecalComp))
		{
			DecalComp = NewObject<UDecalComponent>(this);
			if (DecalComp == nullptr)
			{
				return;
			}
			DecalComp->RegisterComponent();
			ActiveScarDecals[ReuseIdx] = DecalComp;
		}
	}

	// UE Deferred Decal 按 DecalVector.zyx 映射 UV：局部 X 为投射深度，局部 Z 为 UV.x（斩痕长轴），局部 Y 为 UV.y（斩痕宽轴）
	const FVector SurfaceNormal = FVector(Record.WorldNormal).GetSafeNormal();
	const FVector SlashAxis = FVector(Record.WorldForward).GetSafeNormal();
	const FMatrix DecalMatrix = FRotationMatrix::MakeFromXZ(-SurfaceNormal, SlashAxis);

	const float HalfLength = static_cast<float>(FMath::Max<uint16>(Record.Param0, 40)) * 0.5f;
	const float HalfWidth = static_cast<float>(FMath::Max<uint16>(Record.Param1, 10)) * 0.5f;

	DecalComp->DecalSize = FVector(ProjectionDepth * 0.5f, HalfWidth, HalfLength);
	if (ScarMat != nullptr)
	{
		DecalComp->SetDecalMaterial(ScarMat);
	}
	DecalComp->SetWorldLocationAndRotation(FVector(Record.WorldLocation), DecalMatrix.Rotator());
	DecalComp->SetFadeScreenSize(0.0005f);
	DecalComp->MarkRenderStateDirty();
}

FWorldDestructionEventRecord& ASliceableWorldDestructionManager::AppendDestructionEvent(const EWorldDestructionEventType EventType)
{
	FWorldDestructionEventRecord& Record = DestructionLog.Items.Emplace_GetRef();
	Record.EventId = NextEventId++;
	Record.EventType = EventType;
	return Record;
}

void ASliceableWorldDestructionManager::ReplayPendingClientEvents()
{
	if (HasAuthority())
	{
		return;
	}

	TArray<FWorldDestructionEventRecord> PendingRecords;
	for (const FWorldDestructionEventRecord& Record : DestructionLog.Items)
	{
		if (Record.EventId > LastReplayedClientEventId)
		{
			PendingRecords.Add(Record);
		}
	}

	if (PendingRecords.IsEmpty())
	{
		return;
	}

	PendingRecords.Sort([](const FWorldDestructionEventRecord& A, const FWorldDestructionEventRecord& B)
	{
		return A.EventId < B.EventId;
	});

	// 晚加入一次性积压大量历史破坏记录时，跳过一次性飞散动画以快速静默重建战场
	const bool bIsFastForwardReplay = (PendingRecords.Num() > 4);
	for (const FWorldDestructionEventRecord& Record : PendingRecords)
	{
		ApplySingleDestructionEvent(Record, bIsFastForwardReplay);
		LastReplayedClientEventId = Record.EventId;
	}
}

void ASliceableWorldDestructionManager::ApplySingleDestructionEvent(
	const FWorldDestructionEventRecord& Record,
	const bool bIsFastForwardReplay)
{
	switch (Record.EventType)
	{
	case EWorldDestructionEventType::HideSourceTarget:
	{
		if (UPrimitiveComponent* TargetComp = ResolveTargetComponent(Record.TargetRef))
		{
			HideSourceTarget(TargetComp, Record.TargetRef.InstanceIndex);
		}
		break;
	}

	case EWorldDestructionEventType::SkyscraperCollapse:
		ExecuteSkyscraperCollapseEvent(Record, bIsFastForwardReplay);
		break;

	case EWorldDestructionEventType::CosmeticPropSplit:
		ExecuteCosmeticPropSplitEvent(Record, bIsFastForwardReplay);
		break;

	case EWorldDestructionEventType::SurfaceScar:
		if (GetNetMode() != NM_DedicatedServer)
		{
			SpawnPooledSlashScarDecal(Record);
		}
		break;

	default:
		break;
	}
}

void ASliceableWorldDestructionManager::EnforceGlobalDynamicPieceBudget()
{
	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	const int32 MaxGlobalPieces = (Profile != nullptr) ? FMath::Max(Profile->GlobalMaxActiveDynamicPieces, 1) : 36;

	// 清理失效指针
	TrackedGlobalDynamicPieces.RemoveAll([](const TWeakObjectPtr<ASliceableBuildingPieceActor>& WeakPiece)
	{
		const ASliceableBuildingPieceActor* Piece = WeakPiece.Get();
		return !IsValid(Piece) || !Piece->CanBeSliced();
	});

	while (TrackedGlobalDynamicPieces.Num() > MaxGlobalPieces)
	{
		if (ASliceableBuildingPieceActor* OldestPiece = TrackedGlobalDynamicPieces[0].Get(); IsValid(OldestPiece))
		{
			OldestPiece->MarkConsumedBySubSlice();
		}
		TrackedGlobalDynamicPieces.RemoveAt(0);
	}
}

void ASliceableWorldDestructionManager::EnforceGlobalPromotedBuildingBudget()
{
	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	const int32 MaxPromoted = (Profile != nullptr) ? FMath::Max(Profile->GlobalMaxPromotedBuildings, 1) : 64;

	TrackedPromotedBuildings.RemoveAll([](const TWeakObjectPtr<ASliceableBuildingActor>& WeakBuilding)
	{
		return !WeakBuilding.IsValid();
	});

	while (TrackedPromotedBuildings.Num() > MaxPromoted)
	{
		if (ASliceableBuildingActor* OldestBuilding = TrackedPromotedBuildings[0].Get(); IsValid(OldestBuilding))
		{
			TArray<ASliceableBuildingPieceActor*> Pieces;
			OldestBuilding->GetActiveDynamicPieces(Pieces);
			for (ASliceableBuildingPieceActor* Piece : Pieces)
			{
				if (IsValid(Piece))
				{
					Piece->MarkConsumedBySubSlice();
				}
			}
			OldestBuilding->Destroy();
		}
		TrackedPromotedBuildings.RemoveAt(0);
	}
}

void ASliceableWorldDestructionManager::EnforceCosmeticVisualBudgets()
{
	const USliceableWorldProfile* Profile = GetEffectiveProfile();
	const int32 MaxStumps = (Profile != nullptr) ? FMath::Max(Profile->MaxActiveCosmeticStumps, 1) : 160;
	const int32 MaxFlying = (Profile != nullptr) ? FMath::Max(Profile->MaxActiveCosmeticFlyingPieces, 1) : 96;

	while (ActiveCosmeticStumps.Num() > MaxStumps)
	{
		if (IsValid(ActiveCosmeticStumps[0]))
		{
			ActiveCosmeticStumps[0]->DestroyComponent();
		}
		ActiveCosmeticStumps.RemoveAt(0);
	}

	while (ActiveCosmeticFlyingItems.Num() > MaxFlying)
	{
		if (IsValid(ActiveCosmeticFlyingItems[0].MeshComp))
		{
			ActiveCosmeticFlyingItems[0].MeshComp->DestroyComponent();
		}
		ActiveCosmeticFlyingItems.RemoveAt(0);
	}
}

void ASliceableWorldDestructionManager::RefreshVisualTickEnabled()
{
	const bool bShouldTick = !ActiveCosmeticFlyingItems.IsEmpty() || !ActiveCollapsingTowers.IsEmpty();
	SetActorTickEnabled(bShouldTick);
}
