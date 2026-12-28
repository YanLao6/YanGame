#include "SukunaSlash/SliceableBuildingActor.h"

#include "Components/DynamicMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "SukunaSlash/MeshSliceSolver.h"
#include "SukunaSlash/SliceableBuildingPieceActor.h"
#include "SukunaSlash/SliceableBuildingProfile.h"
#include "SukunaSlash/SliceableWorldDestructionManager.h"
#include "Tasks/Task.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SliceableBuildingActor)

DEFINE_LOG_CATEGORY_STATIC(LogSliceableBuilding, Log, All);

ASliceableBuildingActor::ASliceableBuildingActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicateMovement(false);

	AnchoredMeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("AnchoredMeshComponent"));
	AnchoredMeshComponent->SetMobility(EComponentMobility::Movable);
	AnchoredMeshComponent->SetGenerateOverlapEvents(false);
	ASliceableBuildingPieceActor::ConfigureInteractiveBuildingCollision(*AnchoredMeshComponent);

	SetRootComponent(AnchoredMeshComponent);
	PieceActorClass = ASliceableBuildingPieceActor::StaticClass();
}

void ASliceableBuildingActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// 编辑器视口内直接呈现源模型或默认测试建筑盒体，便于摆放与调整尺寸
	if (!HasAnyFlags(RF_ClassDefaultObject) && (GetWorld() == nullptr || !GetWorld()->IsGameWorld()))
	{
		InitializeBaseBuildingMesh();
	}
}

void ASliceableBuildingActor::BeginPlay()
{
	Super::BeginPlay();

	OperationLog.OwnerBuilding = this;
	ApplyNetworkRelevancyFromProfile();

	if (!bBaseMeshInitialized)
	{
		if (!InitializeBaseBuildingMesh())
		{
			UE_LOGF(LogSliceableBuilding, Error,
				"ASliceableBuildingActor::BeginPlay failed to initialize base mesh. Actor=%ls",
				*GetName());
			return;
		}
	}

	if (!HasAuthority())
	{
		ReplayPendingClientOperations();
	}
}

void ASliceableBuildingActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	PendingServerSlices.Reset();
	PendingClientPieces.Reset();
	WaitingClientPieceActors.Reset();
	ActivePieces.Reset();

	for (FClientDebrisVisual& Debris : ActiveDebrisItems)
	{
		if (IsValid(Debris.MeshComp))
		{
			Debris.MeshComp->DestroyComponent();
		}
	}
	ActiveDebrisItems.Reset();

	Super::EndPlay(EndPlayReason);
}

void ASliceableBuildingActor::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (ActiveDebrisItems.IsEmpty())
	{
		RefreshDebrisTickEnabled();
		return;
	}

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const float Gravity = (Profile != nullptr) ? Profile->DebrisGravityCmPerSec2 : 980.0f;

	for (int32 Index = ActiveDebrisItems.Num() - 1; Index >= 0; --Index)
	{
		FClientDebrisVisual& Debris = ActiveDebrisItems[Index];
		Debris.RemainingLifeSeconds -= DeltaSeconds;

		if (!IsValid(Debris.MeshComp) || Debris.RemainingLifeSeconds <= 0.0f)
		{
			if (IsValid(Debris.MeshComp))
			{
				Debris.MeshComp->DestroyComponent();
			}
			ActiveDebrisItems.RemoveAtSwap(Index);
			continue;
		}

		// 纯客户端无碰撞抛体视觉更新 + 尾段平滑缩容消失
		Debris.Velocity.Z -= Gravity * DeltaSeconds;
		Debris.MeshComp->AddWorldOffset(Debris.Velocity * DeltaSeconds, /*bSweep=*/false);
		Debris.MeshComp->AddWorldRotation(Debris.AngularVelocity * DeltaSeconds, /*bSweep=*/false);

		const float LifeRatio = FMath::Clamp(Debris.RemainingLifeSeconds / FMath::Max(Debris.TotalLifeSeconds, 0.01f), 0.0f, 1.0f);
		if (LifeRatio < 0.25f)
		{
			const float FadeScale = FMath::Max(LifeRatio / 0.25f, 0.01f);
			Debris.MeshComp->SetWorldScale3D(GetActorScale3D() * FadeScale);
		}
	}

	RefreshDebrisTickEnabled();
}

void ASliceableBuildingActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ASliceableBuildingActor, OperationLog);
	DOREPLIFETIME_CONDITION(ASliceableBuildingActor, SourceStaticMesh, COND_InitialOnly);
	DOREPLIFETIME_CONDITION(ASliceableBuildingActor, OverrideExteriorMaterials, COND_InitialOnly);
	DOREPLIFETIME_CONDITION(ASliceableBuildingActor, BuildingProfile, COND_InitialOnly);
}

void ASliceableBuildingActor::OnRep_ReplicatedSourceSetup()
{
	if (HasAuthority())
	{
		return;
	}

	ApplyNetworkRelevancyFromProfile();

	// 按需实体化的动态建筑在客户端收到初始源网格/材质/配置后，若尚未初始化或之前回退成了默认盒体则重建基础拓扑
	if (LastReplayedClientOperationId == 0)
	{
		bBaseMeshInitialized = false;
		if (InitializeBaseBuildingMesh())
		{
			ReplayPendingClientOperations();
		}
	}
}

bool ASliceableBuildingActor::CanBeSliced() const
{
	return bBaseMeshInitialized && AnchoredPieceId != INDEX_NONE && ActivePieces.Contains(AnchoredPieceId);
}

ASliceableBuildingActor* ASliceableBuildingActor::GetOwningBuilding() const
{
	return const_cast<ASliceableBuildingActor*>(this);
}

int32 ASliceableBuildingActor::GetSlicePieceId() const
{
	return AnchoredPieceId;
}

bool ASliceableBuildingActor::TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash)
{
	if (!CanBeSliced())
	{
		return false;
	}

	return SubmitWorldSliceForPiece(AnchoredPieceId, WorldSlash);
}

bool ASliceableBuildingActor::SubmitWorldSliceForPiece(const int32 TargetPieceId, const FWorldBoundedSlash& WorldSlash)
{
	if (!HasAuthority() || !bBaseMeshInitialized)
	{
		return false;
	}

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	if (Profile != nullptr && OperationLog.Items.Num() >= Profile->MaxOperationsPerBuilding)
	{
		UE_LOGF(LogSliceableBuilding, Verbose,
			"ASliceableBuildingActor::SubmitWorldSliceForPiece reached max operations (%d) on %ls.",
			Profile->MaxOperationsPerBuilding, *GetName());
		return false;
	}

	if (!ActivePieces.Contains(TargetPieceId))
	{
		return false;
	}

	FPendingServerSlice& Entry = PendingServerSlices.Emplace_GetRef();
	Entry.TargetPieceId = TargetPieceId;
	Entry.WorldSlash = WorldSlash;

	if (!bServerSliceInFlight)
	{
		PumpNextPendingServerSlice();
	}

	return true;
}

void ASliceableBuildingActor::NotifyOperationLogUpdated()
{
	if (!HasAuthority())
	{
		ReplayPendingClientOperations();
	}
}

bool ASliceableBuildingActor::TryProvideClientPieceGeometry(const int32 InPieceId, ASliceableBuildingPieceActor* PieceActor)
{
	if (!IsValid(PieceActor))
	{
		return false;
	}

	TArray<UMaterialInterface*> MaterialList;
	MaterialList.Reserve(CachedMaterials.Num());
	for (UMaterialInterface* Mat : CachedMaterials)
	{
		MaterialList.Add(Mat);
	}

	if (const FPendingClientPieceGeometry* PendingGeo = PendingClientPieces.Find(InPieceId))
	{
		PieceActor->ApplyReplicatedGeometry(PendingGeo->Mesh, PendingGeo->ConvexCollision, MaterialList, PendingGeo->MassKg);
		PendingClientPieces.Remove(InPieceId);
		if (FActivePieceState* ActivePiece = ActivePieces.Find(InPieceId))
		{
			ActivePiece->DynamicActor = PieceActor;
		}
		return true;
	}

	if (FActivePieceState* ActivePiece = ActivePieces.Find(InPieceId))
	{
		ActivePiece->DynamicActor = PieceActor;
		PieceActor->ApplyReplicatedGeometry(ActivePiece->Mesh, ActivePiece->ConvexCollision, MaterialList, ComputePieceMassKg(ActivePiece->VolumeCm3));
		return true;
	}

	// PieceActor 复制早于切割日志到达：登记等待表，待日志重放产出该块后立即回推绑定
	WaitingClientPieceActors.Add(InPieceId, PieceActor);
	return false;
}

bool ASliceableBuildingActor::InitializeFromPromotedSlice(
	UStaticMesh* InSourceStaticMesh,
	const TArray<UMaterialInterface*>& InOverrideMaterials,
	USliceableBuildingProfile* InProfile,
	const FBoundedSliceRequest& FirstQuantizedRequest,
	TArray<FSlicedPieceResult>&& FirstSliceResults)
{
	if (!HasAuthority() || InSourceStaticMesh == nullptr || FirstSliceResults.Num() < 2)
	{
		return false;
	}

	SourceStaticMesh = InSourceStaticMesh;
	BuildingProfile = InProfile;
	OverrideExteriorMaterials.Reset(InOverrideMaterials.Num());
	for (UMaterialInterface* Mat : InOverrideMaterials)
	{
		OverrideExteriorMaterials.Add(Mat);
	}

	OperationLog.OwnerBuilding = this;
	ApplyNetworkRelevancyFromProfile();

	if (!InitializeBaseBuildingMesh())
	{
		return false;
	}

	CommitServerSliceResult(/*SourcePieceId=*/0, FirstQuantizedRequest, GetActorTransform(), MoveTemp(FirstSliceResults));
	return true;
}

void ASliceableBuildingActor::InitializeProceduralBoxForTest(const FVector& HalfExtents, USliceableBuildingProfile* InProfile)
{
	SourceStaticMesh = nullptr;
	OverrideExteriorMaterials.Reset();
	DefaultBoxHalfExtents = HalfExtents;
	BuildingProfile = InProfile;
	OperationLog.OwnerBuilding = this;

	ActivePieces.Reset();
	PendingClientPieces.Reset();
	PendingServerSlices.Reset();
	OperationLog.Items.Reset();
	AnchoredPieceId = 0;
	NextPieceId = 1;
	NextOperationId = 1;
	LastReplayedClientOperationId = 0;
	bBaseMeshInitialized = false;

	ApplyNetworkRelevancyFromProfile();
	InitializeBaseBuildingMesh();
}

void ASliceableBuildingActor::InitializeProceduralMeshForTest(
	UE::Geometry::FDynamicMesh3&& InBaseMesh,
	USliceableBuildingProfile* InProfile)
{
	SourceStaticMesh = nullptr;
	OverrideExteriorMaterials.Reset();
	BuildingProfile = InProfile;
	OperationLog.OwnerBuilding = this;

	ActivePieces.Reset();
	PendingClientPieces.Reset();
	PendingServerSlices.Reset();
	OperationLog.Items.Reset();
	AnchoredPieceId = 0;
	NextPieceId = 1;
	NextOperationId = 1;
	LastReplayedClientOperationId = 0;
	bBaseMeshInitialized = false;

	ApplyNetworkRelevancyFromProfile();
	FinalizeBaseBuildingMesh(MoveTemp(InBaseMesh));
}

void ASliceableBuildingActor::GetActiveDynamicPieces(TArray<ASliceableBuildingPieceActor*>& OutPieces) const
{
	OutPieces.Reset();
	for (const TPair<int32, FActivePieceState>& Pair : ActivePieces)
	{
		if (!Pair.Value.bIsAnchored)
		{
			if (ASliceableBuildingPieceActor* PieceActor = Pair.Value.DynamicActor.Get(); IsValid(PieceActor))
			{
				OutPieces.Add(PieceActor);
			}
		}
	}
}

const USliceableBuildingProfile* ASliceableBuildingActor::GetEffectiveProfile() const
{
	if (IsValid(BuildingProfile))
	{
		return BuildingProfile;
	}
	return GetDefault<USliceableBuildingProfile>();
}

void ASliceableBuildingActor::ApplyNetworkRelevancyFromProfile()
{
	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	if (Profile != nullptr && Profile->bUseSpatialNetRelevancy)
	{
		bAlwaysRelevant = false;
		SetNetCullDistanceSquared(FMath::Square(Profile->NetCullDistanceCm));
	}
}

bool ASliceableBuildingActor::InitializeBaseBuildingMesh()
{
	UE::Geometry::FDynamicMesh3 BaseMesh;
	bool bBuilt = false;

	if (IsValid(SourceStaticMesh))
	{
		bBuilt = FMeshSliceSolver::BuildDynamicMeshFromStaticMesh(*SourceStaticMesh, BaseMesh);
	}

	if (!bBuilt)
	{
		FMeshSliceSolver::BuildBoxMesh(DefaultBoxHalfExtents, /*MaterialID=*/0, BaseMesh);
		// 默认盒体底面对齐 Actor 局部 Z = 0，便于直接放置在地面上作为测试建筑
		for (const int32 VID : BaseMesh.VertexIndicesItr())
		{
			UE::Math::TVector<double> Pos = BaseMesh.GetVertex(VID);
			Pos.Z += static_cast<double>(DefaultBoxHalfExtents.Z);
			BaseMesh.SetVertex(VID, Pos);
		}
	}

	return FinalizeBaseBuildingMesh(MoveTemp(BaseMesh));
}

bool ASliceableBuildingActor::FinalizeBaseBuildingMesh(UE::Geometry::FDynamicMesh3&& BaseMesh)
{
	TArray<UMaterialInterface*> RawMaterials;
	CapMaterialID = BuildMaterialSet(RawMaterials);
	CachedMaterials.Reset(RawMaterials.Num());
	for (UMaterialInterface* Mat : RawMaterials)
	{
		CachedMaterials.Add(Mat);
	}

	double VolumeCm3 = 0.0;
	FVector BoundsMin = FVector::ZeroVector;
	FVector BoundsMax = FVector::ZeroVector;
	FMeshSliceSolver::ComputeMeshMetrics(BaseMesh, VolumeCm3, BoundsMin, BoundsMax);

	AnchorBaseZ = static_cast<double>(BoundsMin.Z);
	ReferenceBaseAreaCm2 = FMath::Max(static_cast<double>(BoundsMax.X - BoundsMin.X) * static_cast<double>(BoundsMax.Y - BoundsMin.Y), 1.0);

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const int32 HullFaceCount = (Profile != nullptr) ? Profile->ConvexHullTargetFaceCount : 24;

	FActivePieceState RootState;
	RootState.PieceId = 0;
	RootState.Generation = 0;
	RootState.bIsAnchored = true;
	RootState.VolumeCm3 = VolumeCm3;
	FMeshSliceSolver::BuildConvexCollisionForMesh(BaseMesh, HullFaceCount, 5.0, RootState.ConvexCollision);
	RootState.Mesh = MoveTemp(BaseMesh);

	ActivePieces.Reset();
	ActivePieces.Add(0, MoveTemp(RootState));
	AnchoredPieceId = 0;
	NextPieceId = 1;
	bBaseMeshInitialized = true;

	ApplyAnchoredPieceToRootComponent(ActivePieces[0]);
	return true;
}

int32 ASliceableBuildingActor::BuildMaterialSet(TArray<UMaterialInterface*>& OutMaterials) const
{
	OutMaterials.Reset();

	if (IsValid(SourceStaticMesh))
	{
		const TArray<FStaticMaterial>& StaticMats = SourceStaticMesh->GetStaticMaterials();
		OutMaterials.Reserve(StaticMats.Num() + 1);
		for (int32 SlotIdx = 0; SlotIdx < StaticMats.Num(); ++SlotIdx)
		{
			UMaterialInterface* ChosenMat = StaticMats[SlotIdx].MaterialInterface;
			if (OverrideExteriorMaterials.IsValidIndex(SlotIdx) && OverrideExteriorMaterials[SlotIdx] != nullptr)
			{
				ChosenMat = OverrideExteriorMaterials[SlotIdx];
			}
			OutMaterials.Add(ChosenMat);
		}
	}
	else if (!OverrideExteriorMaterials.IsEmpty())
	{
		for (UMaterialInterface* Mat : OverrideExteriorMaterials)
		{
			OutMaterials.Add(Mat);
		}
	}

	if (OutMaterials.IsEmpty())
	{
		OutMaterials.Add(DefaultExteriorMaterial);
	}

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	UMaterialInterface* CapMat = (Profile != nullptr) ? Profile->CutCapMaterial.Get() : nullptr;
	if (CapMat != nullptr)
	{
		const int32 ExistingIdx = OutMaterials.IndexOfByKey(CapMat);
		if (ExistingIdx != INDEX_NONE)
		{
			return ExistingIdx;
		}
		return OutMaterials.Add(CapMat);
	}

	return OutMaterials.Num() - 1;
}

void ASliceableBuildingActor::PumpNextPendingServerSlice()
{
	if (!HasAuthority() || bServerSliceInFlight || PendingServerSlices.IsEmpty())
	{
		return;
	}

	const FPendingServerSlice NextReq = PendingServerSlices[0];
	PendingServerSlices.RemoveAt(0);

	const FActivePieceState* SourcePiece = ActivePieces.Find(NextReq.TargetPieceId);
	if (SourcePiece == nullptr)
	{
		PumpNextPendingServerSlice();
		return;
	}

	FTransform SourceWorldTransform = FTransform::Identity;
	if (!GetPieceWorldTransform(NextReq.TargetPieceId, SourceWorldTransform))
	{
		PumpNextPendingServerSlice();
		return;
	}

	FBoundedSliceRequest QuantizedRequest;
	if (!FMeshSliceSolver::TransformWorldSlashToLocalRequest(NextReq.WorldSlash, SourceWorldTransform, QuantizedRequest))
	{
		PumpNextPendingServerSlice();
		return;
	}

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const FMeshSliceSolverConfig SolverConfig = Profile->BuildSolverConfig(CapMaterialID);

	// 拷贝只读输入数据供后台线程安全计算，主线程零阻塞
	UE::Geometry::FDynamicMesh3 SourceMeshCopy = SourcePiece->Mesh;
	const int32 SourcePieceId = NextReq.TargetPieceId;
	const int32 SourceGeneration = SourcePiece->Generation;
	const bool bSourceIsAnchored = SourcePiece->bIsAnchored;
	const double LocalAnchorZ = AnchorBaseZ;
	const double LocalRefBaseArea = ReferenceBaseAreaCm2;

	if (!bUseAsyncSlicing)
	{
		bServerSliceInFlight = true;
		TArray<FSlicedPieceResult> Results;
		const bool bCutOk = FMeshSliceSolver::ExecuteBoundedSlice(
			SourceMeshCopy, SourceGeneration, bSourceIsAnchored, LocalAnchorZ, LocalRefBaseArea, QuantizedRequest, SolverConfig, Results);
		bServerSliceInFlight = false;

		if (bCutOk)
		{
			CommitServerSliceResult(SourcePieceId, QuantizedRequest, SourceWorldTransform, MoveTemp(Results));
		}
		else
		{
			UE_LOGF(LogSliceableBuilding, Verbose,
				"ASliceableBuildingActor slice rejected (cannot separate valid piece). Building=%ls PieceId=%d",
				*GetName(), SourcePieceId);
		}

		PumpNextPendingServerSlice();
		return;
	}

	bServerSliceInFlight = true;
	TWeakObjectPtr<ASliceableBuildingActor> WeakThis(this);

	UE::Tasks::Launch(
		UE_SOURCE_LOCATION,
		[WeakThis, SourcePieceId, SourceGeneration, bSourceIsAnchored, LocalAnchorZ, LocalRefBaseArea, QuantizedRequest, SolverConfig, SourceWorldTransform, SourceMeshCopy = MoveTemp(SourceMeshCopy)]() mutable
		{
			TArray<FSlicedPieceResult> Results;
			const bool bCutOk = FMeshSliceSolver::ExecuteBoundedSlice(
				SourceMeshCopy, SourceGeneration, bSourceIsAnchored, LocalAnchorZ, LocalRefBaseArea, QuantizedRequest, SolverConfig, Results);

			AsyncTask(ENamedThreads::GameThread, [WeakThis, SourcePieceId, QuantizedRequest, SourceWorldTransform, bCutOk, Results = MoveTemp(Results)]() mutable
			{
				ASliceableBuildingActor* Building = WeakThis.Get();
				if (!IsValid(Building))
				{
					return;
				}

				Building->bServerSliceInFlight = false;
				if (bCutOk)
				{
					Building->CommitServerSliceResult(SourcePieceId, QuantizedRequest, SourceWorldTransform, MoveTemp(Results));
				}
				else
				{
					UE_LOGF(LogSliceableBuilding, Verbose,
						"ASliceableBuildingActor async slice rejected (cannot separate valid piece). Building=%ls PieceId=%d",
						*Building->GetName(), SourcePieceId);
				}

				Building->PumpNextPendingServerSlice();
			});
		},
		LowLevelTasks::ETaskPriority::BackgroundNormal);
}

void ASliceableBuildingActor::CommitServerSliceResult(
	const int32 SourcePieceId,
	const FBoundedSliceRequest& QuantizedRequest,
	const FTransform& SourceWorldTransform,
	TArray<FSlicedPieceResult>&& Results)
{
	if (!HasAuthority() || Results.Num() < 2)
	{
		return;
	}

	// 二次核实源块仍然存活（防止异步窗口内被另一条请求消费）
	FActivePieceState* ExistingSource = ActivePieces.Find(SourcePieceId);
	if (ExistingSource == nullptr)
	{
		return;
	}

	const bool bSourceWasAnchored = ExistingSource->bIsAnchored;
	ASliceableBuildingPieceActor* ConsumedDynamicActor = ExistingSource->DynamicActor.Get();

	// 1. 记录权威切割日志并增量复制给所有客户端（每刀约 36 字节，不传输任何顶点）
	const int32 FirstChildId = NextPieceId;
	NextPieceId += Results.Num();

	FSliceOperationRecord& Record = OperationLog.Items.Emplace_GetRef();
	Record.OperationId = NextOperationId++;
	Record.SourcePieceId = SourcePieceId;
	Record.Request = QuantizedRequest;
	Record.FirstChildPieceId = FirstChildId;
	Record.NumChildren = static_cast<uint8>(FMath::Min(Results.Num(), 255));
	Record.ChildStateMask = 0;
	for (int32 ChildIdx = 0; ChildIdx < FMath::Min(Results.Num(), 4); ++ChildIdx)
	{
		Record.ChildStateMask |= static_cast<uint8>(Results[ChildIdx].EncodeStateBits() << (ChildIdx * 2));
	}
	OperationLog.MarkItemDirty(Record);
	ForceNetUpdate();

	// 2. 移除旧源块状态
	if (IsValid(ConsumedDynamicActor))
	{
		ConsumedDynamicActor->MarkConsumedBySubSlice();
	}
	ActivePieces.Remove(SourcePieceId);

	TArray<UMaterialInterface*> MaterialList;
	MaterialList.Reserve(CachedMaterials.Num());
	for (UMaterialInterface* Mat : CachedMaterials)
	{
		MaterialList.Add(Mat);
	}

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const float SlideDelay = (Profile != nullptr) ? Profile->SlideDelaySeconds : 0.08f;
	const bool bSpawnLocalVisuals = (GetNetMode() != NM_DedicatedServer);

	const FVector WorldPlaneNormal = SourceWorldTransform.TransformVectorNoScale(FVector(QuantizedRequest.LocalPlaneNormal)).GetSafeNormal();
	const FVector WorldCutForward = SourceWorldTransform.TransformVectorNoScale(FVector(QuantizedRequest.LocalCutForward)).GetSafeNormal();
	const FVector WorldPlaneOrigin = SourceWorldTransform.TransformPosition(FVector(QuantizedRequest.LocalPlaneOrigin));

	bool bFoundNewAnchoredRoot = false;
	UClass* SpawnPieceClass = (PieceActorClass != nullptr) ? PieceActorClass.Get() : ASliceableBuildingPieceActor::StaticClass();
	ASliceableWorldDestructionManager* WorldDestructionManager = ASliceableWorldDestructionManager::FindInWorld(GetWorld());

	// 3. 分发所有产出子块：锚定块留原地、Interactive 脱离块生成 Chaos 刚体、Debris 仅客户端视觉飞散
	for (int32 ChildIdx = 0; ChildIdx < Results.Num(); ++ChildIdx)
	{
		FSlicedPieceResult& PieceResult = Results[ChildIdx];
		const int32 ChildPieceId = FirstChildId + ChildIdx;

		if (PieceResult.Grade == ESlicePieceGrade::Debris)
		{
			if (bSpawnLocalVisuals)
			{
				SpawnClientDebrisVisual(MoveTemp(PieceResult.Mesh), SourceWorldTransform, QuantizedRequest, PieceResult.LocalCenter);
			}
			continue;
		}

		if (PieceResult.bIsAnchored && !bFoundNewAnchoredRoot)
		{
			bFoundNewAnchoredRoot = true;
			AnchoredPieceId = ChildPieceId;

			FActivePieceState NewAnchored;
			NewAnchored.PieceId = ChildPieceId;
			NewAnchored.Generation = PieceResult.Generation;
			NewAnchored.bIsAnchored = true;
			NewAnchored.VolumeCm3 = PieceResult.VolumeCm3;
			NewAnchored.ConvexCollision = MoveTemp(PieceResult.ConvexCollision);
			NewAnchored.Mesh = MoveTemp(PieceResult.Mesh);

			ApplyAnchoredPieceToRootComponent(NewAnchored);
			ActivePieces.Add(ChildPieceId, MoveTemp(NewAnchored));
			continue;
		}

		// 脱离地基的 Interactive 大块：生成独立网络同步 Chaos 刚体 Actor
		UWorld* World = GetWorld();
		if (World == nullptr)
		{
			continue;
		}

		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = this;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		ASliceableBuildingPieceActor* PieceActor = World->SpawnActor<ASliceableBuildingPieceActor>(SpawnPieceClass, SourceWorldTransform, SpawnParams);
		if (!IsValid(PieceActor))
		{
			continue;
		}

		const FVector WorldPieceCenter = SourceWorldTransform.TransformPosition(PieceResult.LocalCenter);
		const double SideSign = (FVector::DotProduct(WorldPieceCenter - WorldPlaneOrigin, WorldPlaneNormal) >= 0.0) ? 1.0 : -1.0;

		// 沿切面推进方向施加剪切滑落速度 + 法线微分离速度，呈现宿傩斩开后错位滑落倒塌感
		const FVector InitialLinearVel =
			WorldCutForward * static_cast<double>(QuantizedRequest.ShearSlideSpeed) * (SideSign > 0.0 ? 1.0 : 0.35)
			+ WorldPlaneNormal * static_cast<double>(QuantizedRequest.SeparationSpeed) * SideSign;
		const FVector RollAxis = FVector::CrossProduct(WorldPlaneNormal, WorldCutForward).GetSafeNormal();
		const FVector InitialAngularVel = RollAxis * (0.25 * SideSign);

		const float MassKg = ComputePieceMassKg(PieceResult.VolumeCm3);

		FActivePieceState NewDynamic;
		NewDynamic.PieceId = ChildPieceId;
		NewDynamic.Generation = PieceResult.Generation;
		NewDynamic.bIsAnchored = false;
		NewDynamic.VolumeCm3 = PieceResult.VolumeCm3;
		NewDynamic.ConvexCollision = PieceResult.ConvexCollision;
		NewDynamic.Mesh = PieceResult.Mesh;
		NewDynamic.DynamicActor = PieceActor;

		PieceActor->InitializeFromSliceResult(
			this,
			ChildPieceId,
			MoveTemp(PieceResult.Mesh),
			PieceResult.ConvexCollision,
			MaterialList,
			MassKg,
			InitialLinearVel,
			InitialAngularVel,
			SlideDelay);

		ActivePieces.Add(ChildPieceId, MoveTemp(NewDynamic));

		if (WorldDestructionManager != nullptr)
		{
			WorldDestructionManager->RegisterGlobalDynamicPiece(PieceActor);
		}
	}

	if (bSourceWasAnchored && !bFoundNewAnchoredRoot)
	{
		ClearAnchoredRootComponent();
	}

	EnforceActiveDynamicPieceBudget();

	UE_LOGF(LogSliceableBuilding, Log,
		"ASliceableBuildingActor committed slice. Building=%ls OpId=%d SourcePiece=%d Children=%d ActivePieces=%d",
		*GetName(), Record.OperationId, SourcePieceId, Results.Num(), ActivePieces.Num());
}

void ASliceableBuildingActor::ReplayPendingClientOperations()
{
	if (HasAuthority() || !bBaseMeshInitialized || bClientReplayInFlight)
	{
		return;
	}

	TArray<FSliceOperationRecord> PendingRecords;
	for (const FSliceOperationRecord& Record : OperationLog.Items)
	{
		if (Record.OperationId > LastReplayedClientOperationId)
		{
			PendingRecords.Add(Record);
		}
	}

	if (PendingRecords.IsEmpty())
	{
		return;
	}

	PendingRecords.Sort([](const FSliceOperationRecord& A, const FSliceOperationRecord& B)
	{
		return A.OperationId < B.OperationId;
	});

	const bool bIsFastForwardReplay = (PendingRecords.Num() > 1);
	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const FMeshSliceSolverConfig SolverConfig = Profile->BuildSolverConfig(CapMaterialID);
	const double LocalAnchorZ = AnchorBaseZ;
	const double LocalRefBaseArea = ReferenceBaseAreaCm2;

	// 同步测试模式直接在当前线程重放
	if (!bUseAsyncSlicing)
	{
		for (const FSliceOperationRecord& Record : PendingRecords)
		{
			const FActivePieceState* SourcePiece = ActivePieces.Find(Record.SourcePieceId);
			if (SourcePiece == nullptr)
			{
				LastReplayedClientOperationId = Record.OperationId;
				continue;
			}

			FTransform SourceWorldTransform = GetActorTransform();
			GetPieceWorldTransform(Record.SourcePieceId, SourceWorldTransform);

			TArray<FSlicedPieceResult> Results;
			const bool bCutOk = FMeshSliceSolver::ExecuteBoundedSlice(
				SourcePiece->Mesh,
				SourcePiece->Generation,
				SourcePiece->bIsAnchored,
				LocalAnchorZ,
				LocalRefBaseArea,
				Record.Request,
				SolverConfig,
				Results);

			if (bCutOk && Results.Num() >= 2)
			{
				CommitClientOperationOutcome(Record, SourceWorldTransform, MoveTemp(Results), bIsFastForwardReplay);
			}
			LastReplayedClientOperationId = Record.OperationId;
		}
		return;
	}

	// 实战模式：将所有积压日志（含晚加入 JIP 多条记录）整批推入后台工作线程连续重放，主线程零卡顿
	struct FWorkerPieceSnapshot
	{
		int32 Generation = 0;
		bool bIsAnchored = false;
		UE::Geometry::FDynamicMesh3 Mesh;
	};

	TMap<int32, FWorkerPieceSnapshot> PieceSnapshots;
	PieceSnapshots.Reserve(ActivePieces.Num());
	for (const TPair<int32, FActivePieceState>& Pair : ActivePieces)
	{
		FWorkerPieceSnapshot Snap;
		Snap.Generation = Pair.Value.Generation;
		Snap.bIsAnchored = Pair.Value.bIsAnchored;
		Snap.Mesh = Pair.Value.Mesh;
		PieceSnapshots.Add(Pair.Key, MoveTemp(Snap));
	}

	TMap<int32, FTransform> KnownTransforms;
	for (const TPair<int32, FActivePieceState>& Pair : ActivePieces)
	{
		FTransform PieceTM = GetActorTransform();
		GetPieceWorldTransform(Pair.Key, PieceTM);
		KnownTransforms.Add(Pair.Key, PieceTM);
	}
	const FTransform BuildingWorldTransform = GetActorTransform();

	bClientReplayInFlight = true;
	TWeakObjectPtr<ASliceableBuildingActor> WeakThis(this);

	UE::Tasks::Launch(
		UE_SOURCE_LOCATION,
		[WeakThis, PendingRecords = MoveTemp(PendingRecords), PieceSnapshots = MoveTemp(PieceSnapshots), KnownTransforms = MoveTemp(KnownTransforms), BuildingWorldTransform, SolverConfig, LocalAnchorZ, LocalRefBaseArea, bIsFastForwardReplay]() mutable
		{
			TArray<FClientAsyncOperationOutcome> Outcomes;
			Outcomes.Reserve(PendingRecords.Num());

			for (const FSliceOperationRecord& Record : PendingRecords)
			{
				FClientAsyncOperationOutcome& Outcome = Outcomes.Emplace_GetRef();
				Outcome.Record = Record;
				if (const FTransform* KnownTM = KnownTransforms.Find(Record.SourcePieceId))
				{
					Outcome.SourceWorldTransform = *KnownTM;
				}
				else
				{
					Outcome.SourceWorldTransform = BuildingWorldTransform;
				}

				const FWorkerPieceSnapshot* SourceSnap = PieceSnapshots.Find(Record.SourcePieceId);
				if (SourceSnap == nullptr)
				{
					continue;
				}

				TArray<FSlicedPieceResult> Results;
				const bool bCutOk = FMeshSliceSolver::ExecuteBoundedSlice(
					SourceSnap->Mesh,
					SourceSnap->Generation,
					SourceSnap->bIsAnchored,
					LocalAnchorZ,
					LocalRefBaseArea,
					Record.Request,
					SolverConfig,
					Results);

				if (!bCutOk || Results.Num() < 2)
				{
					continue;
				}

				// 在工作线程内同步推演 PieceSnapshots，支持连续多条 JIP 递归切割日志一口气重放完成
				PieceSnapshots.Remove(Record.SourcePieceId);
				for (int32 ChildIdx = 0; ChildIdx < Results.Num(); ++ChildIdx)
				{
					const bool bAuthInteractive = (ChildIdx < 4) ? Record.IsChildInteractive(ChildIdx) : (Results[ChildIdx].Grade == ESlicePieceGrade::Interactive);
					const bool bAuthAnchored = (ChildIdx < 4) ? Record.IsChildAnchored(ChildIdx) : Results[ChildIdx].bIsAnchored;
					if (!bAuthInteractive)
					{
						continue;
					}

					const int32 ChildPieceId = Record.FirstChildPieceId + ChildIdx;
					FWorkerPieceSnapshot NextSnap;
					NextSnap.Generation = Results[ChildIdx].Generation;
					NextSnap.bIsAnchored = bAuthAnchored;
					NextSnap.Mesh = Results[ChildIdx].Mesh;
					PieceSnapshots.Add(ChildPieceId, MoveTemp(NextSnap));
				}

				Outcome.bCutSucceeded = true;
				Outcome.Results = MoveTemp(Results);
			}

			AsyncTask(ENamedThreads::GameThread, [WeakThis, Outcomes = MoveTemp(Outcomes), bIsFastForwardReplay]() mutable
			{
				ASliceableBuildingActor* Building = WeakThis.Get();
				if (!IsValid(Building))
				{
					return;
				}

				Building->bClientReplayInFlight = false;
				for (FClientAsyncOperationOutcome& Outcome : Outcomes)
				{
					if (Outcome.Record.OperationId <= Building->LastReplayedClientOperationId)
					{
						continue;
					}
					if (Outcome.bCutSucceeded && Outcome.Results.Num() >= 2)
					{
						Building->CommitClientOperationOutcome(Outcome.Record, Outcome.SourceWorldTransform, MoveTemp(Outcome.Results), bIsFastForwardReplay);
					}
					Building->LastReplayedClientOperationId = Outcome.Record.OperationId;
				}

				// 若后台计算期间又到达了新的复制日志，继续排空队列
				Building->ReplayPendingClientOperations();
			});
		},
		LowLevelTasks::ETaskPriority::BackgroundNormal);
}

void ASliceableBuildingActor::CommitClientOperationOutcome(
	const FSliceOperationRecord& Record,
	const FTransform& SourceWorldTransform,
	TArray<FSlicedPieceResult>&& Results,
	const bool bIsFastForwardReplay)
{
	const FActivePieceState* SourcePiece = ActivePieces.Find(Record.SourcePieceId);
	if (SourcePiece == nullptr || Results.Num() < 2)
	{
		return;
	}

	const bool bSourceWasAnchored = SourcePiece->bIsAnchored;
	ActivePieces.Remove(Record.SourcePieceId);

	TArray<UMaterialInterface*> MaterialList;
	MaterialList.Reserve(CachedMaterials.Num());
	for (UMaterialInterface* Mat : CachedMaterials)
	{
		MaterialList.Add(Mat);
	}

	bool bFoundNewAnchoredRoot = false;
	for (int32 ChildIdx = 0; ChildIdx < Results.Num(); ++ChildIdx)
	{
		FSlicedPieceResult& PieceResult = Results[ChildIdx];
		const int32 ChildPieceId = Record.FirstChildPieceId + ChildIdx;

		const bool bAuthoritativeInteractive = (ChildIdx < 4) ? Record.IsChildInteractive(ChildIdx) : (PieceResult.Grade == ESlicePieceGrade::Interactive);
		const bool bAuthoritativeAnchored = (ChildIdx < 4) ? Record.IsChildAnchored(ChildIdx) : PieceResult.bIsAnchored;

		if (!bAuthoritativeInteractive)
		{
			if (!bIsFastForwardReplay)
			{
				SpawnClientDebrisVisual(MoveTemp(PieceResult.Mesh), SourceWorldTransform, Record.Request, PieceResult.LocalCenter);
			}
			continue;
		}

		if (bAuthoritativeAnchored && !bFoundNewAnchoredRoot)
		{
			bFoundNewAnchoredRoot = true;
			AnchoredPieceId = ChildPieceId;

			FActivePieceState NewAnchored;
			NewAnchored.PieceId = ChildPieceId;
			NewAnchored.Generation = PieceResult.Generation;
			NewAnchored.bIsAnchored = true;
			NewAnchored.VolumeCm3 = PieceResult.VolumeCm3;
			NewAnchored.ConvexCollision = MoveTemp(PieceResult.ConvexCollision);
			NewAnchored.Mesh = MoveTemp(PieceResult.Mesh);

			ApplyAnchoredPieceToRootComponent(NewAnchored);
			ActivePieces.Add(ChildPieceId, MoveTemp(NewAnchored));
			continue;
		}

		const float MassKg = ComputePieceMassKg(PieceResult.VolumeCm3);

		FActivePieceState NewDynamic;
		NewDynamic.PieceId = ChildPieceId;
		NewDynamic.Generation = PieceResult.Generation;
		NewDynamic.bIsAnchored = false;
		NewDynamic.VolumeCm3 = PieceResult.VolumeCm3;
		NewDynamic.ConvexCollision = PieceResult.ConvexCollision;
		NewDynamic.Mesh = PieceResult.Mesh;
		ActivePieces.Add(ChildPieceId, MoveTemp(NewDynamic));

		if (TWeakObjectPtr<ASliceableBuildingPieceActor>* WaitingPtr = WaitingClientPieceActors.Find(ChildPieceId))
		{
			if (ASliceableBuildingPieceActor* WaitingActor = WaitingPtr->Get(); IsValid(WaitingActor))
			{
				ActivePieces[ChildPieceId].DynamicActor = WaitingActor;
				WaitingActor->ApplyReplicatedGeometry(PieceResult.Mesh, PieceResult.ConvexCollision, MaterialList, MassKg);
				WaitingClientPieceActors.Remove(ChildPieceId);
				continue;
			}
			WaitingClientPieceActors.Remove(ChildPieceId);
		}

		FPendingClientPieceGeometry PendingGeo;
		PendingGeo.Mesh = MoveTemp(PieceResult.Mesh);
		PendingGeo.ConvexCollision = MoveTemp(PieceResult.ConvexCollision);
		PendingGeo.MassKg = MassKg;
		PendingClientPieces.Add(ChildPieceId, MoveTemp(PendingGeo));
	}

	if (bSourceWasAnchored && !bFoundNewAnchoredRoot)
	{
		ClearAnchoredRootComponent();
	}
}

void ASliceableBuildingActor::SpawnClientDebrisVisual(
	UE::Geometry::FDynamicMesh3&& DebrisMesh,
	const FTransform& SourceWorldTransform,
	const FBoundedSliceRequest& Request,
	const FVector& LocalCenter)
{
	UDynamicMeshComponent* DebrisComp = NewObject<UDynamicMeshComponent>(this);
	if (DebrisComp == nullptr)
	{
		return;
	}

	// 小块严格无碰撞、不可被射线检测、不可再斩击
	DebrisComp->SetMobility(EComponentMobility::Movable);
	DebrisComp->bDisableCollision = true;
	DebrisComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DebrisComp->SetGenerateOverlapEvents(false);
	DebrisComp->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);

	TArray<UMaterialInterface*> MaterialList;
	MaterialList.Reserve(CachedMaterials.Num());
	for (UMaterialInterface* Mat : CachedMaterials)
	{
		MaterialList.Add(Mat);
	}

	// 将 Debris 网格顶点平移至自身几何中心，确保翻滚与尾段缩容围绕质心自然进行
	const UE::Math::TVector<double> CenterOffset(LocalCenter.X, LocalCenter.Y, LocalCenter.Z);
	for (const int32 VID : DebrisMesh.VertexIndicesItr())
	{
		DebrisMesh.SetVertex(VID, DebrisMesh.GetVertex(VID) - CenterOffset);
	}

	FTransform DebrisWorldTransform = SourceWorldTransform;
	DebrisWorldTransform.SetTranslation(SourceWorldTransform.TransformPosition(LocalCenter));

	DebrisComp->ConfigureMaterialSet(MaterialList, true);
	DebrisComp->SetMesh(MoveTemp(DebrisMesh));
	DebrisComp->SetWorldTransform(DebrisWorldTransform);
	DebrisComp->RegisterComponent();

	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const float LifeSpan = (Profile != nullptr) ? Profile->DebrisLifeSpanSeconds : 3.0f;
	const float ScatterSpeed = (Profile != nullptr) ? Profile->DebrisScatterSpeed : 240.0f;

	const FVector WorldPlaneOrigin = SourceWorldTransform.TransformPosition(FVector(Request.LocalPlaneOrigin));
	const FVector WorldPlaneNormal = SourceWorldTransform.TransformVectorNoScale(FVector(Request.LocalPlaneNormal)).GetSafeNormal();
	const FVector WorldCutForward = SourceWorldTransform.TransformVectorNoScale(FVector(Request.LocalCutForward)).GetSafeNormal();
	const FVector WorldCenter = SourceWorldTransform.TransformPosition(LocalCenter);
	const double SideSign = (FVector::DotProduct(WorldCenter - WorldPlaneOrigin, WorldPlaneNormal) >= 0.0) ? 1.0 : -1.0;

	FClientDebrisVisual& Entry = ActiveDebrisItems.Emplace_GetRef();
	Entry.MeshComp = DebrisComp;
	Entry.Velocity = WorldCutForward * ScatterSpeed + WorldPlaneNormal * (ScatterSpeed * 0.65 * SideSign) + FVector::UpVector * (ScatterSpeed * 0.35);
	Entry.AngularVelocity = FRotator(140.0 * SideSign, 110.0, -90.0 * SideSign);
	Entry.RemainingLifeSeconds = LifeSpan;
	Entry.TotalLifeSeconds = LifeSpan;

	RefreshDebrisTickEnabled();
}

void ASliceableBuildingActor::EnforceActiveDynamicPieceBudget()
{
	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const int32 MaxActive = (Profile != nullptr) ? Profile->MaxActiveDynamicPiecesPerBuilding : 16;

	TArray<int32> DynamicPieceIds;
	for (const TPair<int32, FActivePieceState>& Pair : ActivePieces)
	{
		if (!Pair.Value.bIsAnchored && Pair.Value.DynamicActor.IsValid())
		{
			DynamicPieceIds.Add(Pair.Key);
		}
	}

	if (DynamicPieceIds.Num() <= MaxActive)
	{
		return;
	}

	// 优先淘汰最早生成的较老动态大块，控制 PVP 活跃刚体总量
	DynamicPieceIds.Sort();
	const int32 NumToEvict = DynamicPieceIds.Num() - MaxActive;
	for (int32 i = 0; i < NumToEvict; ++i)
	{
		const int32 EvictId = DynamicPieceIds[i];
		if (FActivePieceState* EvictState = ActivePieces.Find(EvictId))
		{
			if (ASliceableBuildingPieceActor* PieceActor = EvictState->DynamicActor.Get(); IsValid(PieceActor))
			{
				PieceActor->MarkConsumedBySubSlice();
			}
			ActivePieces.Remove(EvictId);
		}
	}
}

bool ASliceableBuildingActor::GetPieceWorldTransform(const int32 InPieceId, FTransform& OutTransform) const
{
	const FActivePieceState* State = ActivePieces.Find(InPieceId);
	if (State == nullptr)
	{
		return false;
	}

	if (State->bIsAnchored)
	{
		OutTransform = GetActorTransform();
		return true;
	}

	if (const ASliceableBuildingPieceActor* PieceActor = State->DynamicActor.Get(); IsValid(PieceActor))
	{
		OutTransform = PieceActor->GetActorTransform();
		return true;
	}

	return false;
}

float ASliceableBuildingActor::ComputePieceMassKg(const double VolumeCm3) const
{
	const USliceableBuildingProfile* Profile = GetEffectiveProfile();
	const double DensityKgPerM3 = (Profile != nullptr) ? static_cast<double>(Profile->MassDensityKgPerCubicMeter) : 1800.0;
	const double VolumeM3 = FMath::Max(VolumeCm3 * 1e-6, 0.02);
	return static_cast<float>(FMath::Clamp(VolumeM3 * DensityKgPerM3, 50.0, 200000.0));
}

void ASliceableBuildingActor::ApplyAnchoredPieceToRootComponent(const FActivePieceState& AnchoredState)
{
	if (AnchoredMeshComponent == nullptr)
	{
		return;
	}

	TArray<UMaterialInterface*> MaterialList;
	MaterialList.Reserve(CachedMaterials.Num());
	for (UMaterialInterface* Mat : CachedMaterials)
	{
		MaterialList.Add(Mat);
	}

	ASliceableBuildingPieceActor::ConfigureInteractiveBuildingCollision(*AnchoredMeshComponent);
	AnchoredMeshComponent->SetSimulatePhysics(false);
	AnchoredMeshComponent->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
	AnchoredMeshComponent->ConfigureMaterialSet(MaterialList, true);

	UE::Geometry::FDynamicMesh3 CopyMesh = AnchoredState.Mesh;
	AnchoredMeshComponent->SetMesh(MoveTemp(CopyMesh));
	AnchoredMeshComponent->SetSimpleCollisionShapes(AnchoredState.ConvexCollision, /*bUpdateCollision=*/true);
	AnchoredMeshComponent->SetVisibility(true, true);
}

void ASliceableBuildingActor::ClearAnchoredRootComponent()
{
	AnchoredPieceId = INDEX_NONE;
	if (AnchoredMeshComponent != nullptr)
	{
		AnchoredMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		AnchoredMeshComponent->SetVisibility(false, true);
		UE::Geometry::FDynamicMesh3 EmptyMesh;
		AnchoredMeshComponent->SetMesh(MoveTemp(EmptyMesh));
	}
}

void ASliceableBuildingActor::RefreshDebrisTickEnabled()
{
	SetActorTickEnabled(!ActiveDebrisItems.IsEmpty());
}
