#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

#include "Async/Async.h"
#include "Chaos/CollisionFilterData.h"
#include "Chaos/PBDRigidClustering.h"
#include "Chaos/PBDRigidClusteringAlgo.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "DrawDebugHelpers.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "NiagaraComponent.h"
#include "PBDRigidsSolver.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosDebrisTimeDilationCallback.h"
#include "SukunaSlash/ChaosSlashSlideContactModifier.h"
#include "SukunaSlash/SlashScarManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosSlashDestructionSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogChaosSlashDestruction, Log, All);

namespace ChaosSlashConsoleVariables
{
	static float DrawChaosFieldBoxDuration = 0.0f;
	static FAutoConsoleVariableRef CVarDrawChaosFieldBoxDuration(
		TEXT("SukunaSlash.DrawChaosFieldBoxDuration"),
		DrawChaosFieldBoxDuration,
		TEXT("绘制宿傩 Chaos 有界切面盒的持续时间（秒），0 表示关闭。"),
		ECVF_Default);
}

namespace
{
	// 定向盒按 100 cm 单位立方体换算 Scale
	constexpr double BoxFalloffUnitSizeCm = 100.0;
	// 刀面向入射反方向回缩余量，确保紧贴外立面的边交点稳定落入有界刀面
	constexpr double EntryBackPaddingCm = 28.0;
	// 真实断口交点包围盒外扩余量与最小尺度（cm），确保细柱与单边断口均有紧凑稳定的生成带
	constexpr float SeamBoundsEdgePaddingCm = 14.0f;
	constexpr float MinSeamHalfExtentCm = 18.0f;

	struct FChaosDynamicClusterPhysicsLimits
	{
		float MaxDepenetrationVelocity = 90.0f;
		float MaxLinearSpeed = 1050.0f;
		float MaxAngularSpeedRad = 4.5f;
		float LinearDrag = 0.25f;
		float AngularDrag = 0.65f;
		float SleepThresholdMultiplier = 2.5f;
		float MaxPairDepenetrationStepCm = 1.2f;
		bool bDetachedDebrisStaticSurfaceOnly = true;

		static FChaosDynamicClusterPhysicsLimits FromProfile(const UChaosDestructionProfile* Profile)
		{
			FChaosDynamicClusterPhysicsLimits Limits;
			if (Profile != nullptr)
			{
				Limits.MaxDepenetrationVelocity = Profile->MaxClusterDepenetrationVelocity;
				Limits.MaxLinearSpeed = Profile->MaxDynamicClusterLinearSpeed;
				Limits.MaxAngularSpeedRad = Profile->MaxDynamicClusterAngularSpeedRad;
				Limits.LinearDrag = Profile->DynamicClusterLinearDrag;
				Limits.AngularDrag = Profile->DynamicClusterAngularDrag;
				Limits.SleepThresholdMultiplier = Profile->DynamicClusterSleepThresholdMultiplier;
				Limits.MaxPairDepenetrationStepCm = Profile->MaxClusterPairDepenetrationStepCm;
				Limits.bDetachedDebrisStaticSurfaceOnly = Profile->bDetachedDebrisStaticSurfaceOnly;
			}
			return Limits;
		}
	};

	void ApplyStaticSurfaceOnlyFilterToParticle_Internal(
		Chaos::FPBDRigidClusteredParticleHandle* RootParticle,
		const Chaos::FRigidClustering::FClusterMap& ChildrenMap,
		Chaos::FPBDRigidsEvolution* Evolution)
	{
		if (RootParticle == nullptr)
		{
			return;
		}

		const uint64 AllowedBlockMask = UChaosSlashDestructionSubsystem::GetDetachedDebrisStaticOnlyBlockChannelMask();
		TArray<Chaos::FPBDRigidClusteredParticleHandle*, TInlineAllocator<32>> Stack;
		Stack.Add(RootParticle);

		while (!Stack.IsEmpty())
		{
			Chaos::FPBDRigidClusteredParticleHandle* Current = Stack.Pop(EAllowShrinking::No);
			if (Current == nullptr)
			{
				continue;
			}

			Current->SetOneWayInteraction(true);

			for (const TUniquePtr<Chaos::FPerShapeData>& Shape : Current->ShapesArray())
			{
				if (Shape == nullptr)
				{
					continue;
				}

				PRAGMA_DISABLE_INTERNAL_WARNINGS
				const Chaos::Filter::FShapeFilterData CurrentFilter = Shape->GetShapeFilterData();
				const Chaos::Filter::FShapeFilterData StaticOnlyFilter = Chaos::Filter::FShapeFilterBuilder(CurrentFilter)
					.SetBlockChannelMask(AllowedBlockMask)
					.SetOverlapChannelMask(0)
					.Build();
				PRAGMA_ENABLE_INTERNAL_WARNINGS
				Shape->SetShapeFilterData(StaticOnlyFilter);
			}

			if (const TArray<Chaos::FPBDRigidParticleHandle*>* ChildList = ChildrenMap.Find(Current))
			{
				for (Chaos::FPBDRigidParticleHandle* Child : *ChildList)
				{
					if (Chaos::FPBDRigidClusteredParticleHandle* ClusteredChild = Child ? Child->CastToClustered() : nullptr)
					{
						Stack.Add(ClusteredChild);
					}
				}
			}
		}

		if (Evolution != nullptr)
		{
			Evolution->DirtyParticle(*RootParticle);
			Evolution->InvalidateParticle(RootParticle);
		}
	}

	void ApplyDynamicClusterPhysicsLimits_Internal(
		Chaos::FPBDRigidClusteredParticleHandle* Particle,
		const FChaosDynamicClusterPhysicsLimits& Limits)
	{
		if (Particle == nullptr)
		{
			return;
		}

		Particle->SetInitialOverlapDepenetrationVelocity(Limits.MaxDepenetrationVelocity);
		Particle->SetMaxLinearSpeedSq(FMath::Square(Limits.MaxLinearSpeed));
		Particle->SetMaxAngularSpeedSq(FMath::Square(Limits.MaxAngularSpeedRad));
		Particle->SetLinearEtherDrag(Limits.LinearDrag);
		Particle->SetAngularEtherDrag(Limits.AngularDrag);
		Particle->SetSleepThresholdMultiplier(Limits.SleepThresholdMultiplier);
	}

	FVector ComputeEdgePlaneCrossingWorld(
		const FVector& WorldPosA,
		const FVector& WorldPosB,
		const FVector& PlaneOrigin,
		const FVector& SafeNormal)
	{
		const double DistA = FVector::DotProduct(WorldPosA - PlaneOrigin, SafeNormal);
		const double DistB = FVector::DotProduct(WorldPosB - PlaneOrigin, SafeNormal);
		const double Delta = DistB - DistA;
		const double Alpha = (FMath::Abs(Delta) > UE_SMALL_NUMBER)
			? FMath::Clamp(-DistA / Delta, 0.0, 1.0)
			: 0.5;
		return FMath::Lerp(WorldPosA, WorldPosB, Alpha);
	}

	int32 CountConnectedIslandsInCluster(
		const TArray<Chaos::FPBDRigidParticleHandle*>& Children,
		const Chaos::FPBDRigidClusteredParticleHandle* ClusterParent)
	{
		TSet<const Chaos::FPBDRigidParticleHandle*> Visited;
		Visited.Reserve(Children.Num());
		TArray<const Chaos::FPBDRigidParticleHandle*> Stack;
		Stack.Reserve(Children.Num());

		int32 IslandCount = 0;
		for (const Chaos::FPBDRigidParticleHandle* Child : Children)
		{
			if (Child == nullptr || Visited.Contains(Child))
			{
				continue;
			}

			++IslandCount;
			Visited.Add(Child);
			Stack.Reset();
			Stack.Add(Child);

			while (!Stack.IsEmpty())
			{
				const Chaos::FPBDRigidParticleHandle* Curr = Stack.Pop(EAllowShrinking::No);
				const Chaos::FPBDRigidClusteredParticleHandle* ClusteredCurr = Curr ? Curr->CastToClustered() : nullptr;
				if (ClusteredCurr == nullptr)
				{
					continue;
				}

				for (const Chaos::TConnectivityEdge<Chaos::FReal>& Edge : ClusteredCurr->ConnectivityEdges())
				{
					const Chaos::FPBDRigidClusteredParticleHandle* Sibling = Edge.Sibling ? Edge.Sibling->CastToClustered() : nullptr;
					if (Sibling != nullptr && Sibling->Parent() == ClusterParent && !Visited.Contains(Sibling))
					{
						Visited.Add(Sibling);
						Stack.Add(Sibling);
					}
				}
			}
		}

		return IslandCount;
	}

	// 收集代理当前所有活跃的顶层集群（遍历 Parent() 以覆盖递归切出的内部集群）
	void CollectActiveTopLevelClusters(
		const FGeometryCollectionPhysicsProxy* Proxy,
		TArray<Chaos::FPBDRigidClusteredParticleHandle*>& OutActiveClusters)
	{
		OutActiveClusters.Reset();
		if (Proxy == nullptr)
		{
			return;
		}

		TSet<Chaos::FPBDRigidClusteredParticleHandle*> Visited;
		const TArray<Chaos::FPBDRigidClusteredParticleHandle*> Particles = Proxy->GetUnorderedParticles_Internal();
		for (Chaos::FPBDRigidClusteredParticleHandle* Particle : Particles)
		{
			if (Particle == nullptr)
			{
				continue;
			}

			Chaos::FPBDRigidClusteredParticleHandle* Top = Particle;
			while (Top->Parent() != nullptr)
			{
				Top = Top->Parent();
			}

			if (!Top->Disabled() && Top->ClusterIds().NumChildren > 0 && Top->PhysicsProxy() == Proxy)
			{
				bool bAlreadyVisited = false;
				Visited.Add(Top, &bAlreadyVisited);
				if (!bAlreadyVisited)
				{
					OutActiveClusters.Add(Top);
				}
			}
		}
	}

	// 递归收集动态集群（或单块叶刚体）包含的全部一级叶碎块 TransformIndex，用于通知辅助距离场代理隐藏对应实例
	void CollectDetachedLeafTransformIndices_Internal(
		const FGeometryCollectionPhysicsProxy* Proxy,
		const Chaos::FPBDRigidClusteredParticleHandle* RootParticle,
		const Chaos::FRigidClustering::FClusterMap& ChildrenMap,
		TSet<int32>& InOutSeenIndices,
		TArray<int32>& OutLeafIndices)
	{
		if (Proxy == nullptr || RootParticle == nullptr)
		{
			return;
		}

		TArray<const Chaos::FPBDRigidClusteredParticleHandle*, TInlineAllocator<32>> Stack;
		Stack.Add(RootParticle);

		while (!Stack.IsEmpty())
		{
			const Chaos::FPBDRigidClusteredParticleHandle* Current = Stack.Pop(EAllowShrinking::No);
			if (Current == nullptr)
			{
				continue;
			}

			if (!Current->InternalCluster())
			{
				const int32 TransformIdx = Proxy->GetTransformGroupIndexFromHandle(Current);
				if (TransformIdx != INDEX_NONE)
				{
					bool bAlreadySeen = false;
					InOutSeenIndices.Add(TransformIdx, &bAlreadySeen);
					if (!bAlreadySeen)
					{
						OutLeafIndices.Add(TransformIdx);
					}
				}
			}

			if (const TArray<Chaos::FPBDRigidParticleHandle*>* ChildList = ChildrenMap.Find(const_cast<Chaos::FPBDRigidClusteredParticleHandle*>(Current)))
			{
				for (const Chaos::FPBDRigidParticleHandle* Child : *ChildList)
				{
					if (const Chaos::FPBDRigidClusteredParticleHandle* ClusteredChild = Child ? Child->CastToClustered() : nullptr)
					{
						Stack.Add(ClusteredChild);
					}
				}
			}
		}
	}

	// 服务端空间断边与客户端精确边集重放共用的物理线程单面断连分裂执行器
	template <typename TSeverEdgesInClusterFn>
	void ExecuteConnectionCutOnProxy_Internal(
		FGeometryCollectionPhysicsProxy* Proxy,
		Chaos::FPBDRigidsEvolution* Evolution,
		const FVector& PlaneOrigin,
		const FVector& PlaneNormal,
		const FVector& CutForward,
		const double ShearSlideSpeed,
		const double SeparationSpeed,
		const double TumbleSpeedRad,
		const FChaosDynamicClusterPhysicsLimits& PhysicsLimits,
		const TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe>& SlidePairRegistry,
		const TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe>& TimeDilationRegistry,
		const Chaos::FReal CurrentSimTime,
		const double CutServerTime,
		const Chaos::FReal SeamSlideAssistDuration,
		const Chaos::FReal SeamSupportNormalMinDot,
		TSeverEdgesInClusterFn&& SeverEdgesInClusterFn,
		TArray<uint32>& OutSeveredEdgePairs,
		TArray<int32>& OutDetachedTransformIndices,
		TArray<TArray<int32>>& OutDetachedClusterLeafGroups,
		TArray<FVector>& OutSeamCrossPoints,
		bool& bOutDidSplitAnyCluster)
	{
		OutSeveredEdgePairs.Reset();
		OutDetachedTransformIndices.Reset();
		OutDetachedClusterLeafGroups.Reset();
		OutSeamCrossPoints.Reset();
		bOutDidSplitAnyCluster = false;

		if (Proxy == nullptr || Evolution == nullptr)
		{
			return;
		}

		if (SlidePairRegistry.IsValid())
		{
			SlidePairRegistry->SetMaxPairDepenetrationStep_Internal(static_cast<Chaos::FReal>(PhysicsLimits.MaxPairDepenetrationStepCm));
		}

		TSet<int32> SeenDetachedIndices;

		Chaos::FRigidClustering& RigidClustering = Evolution->GetRigidClustering();
		const Chaos::FRigidClustering::FClusterMap& ChildrenMap = RigidClustering.GetChildrenMap();

		TArray<Chaos::FPBDRigidClusteredParticleHandle*> ActiveClusters;
		CollectActiveTopLevelClusters(Proxy, ActiveClusters);
		if (ActiveClusters.IsEmpty())
		{
			return;
		}

		const FVector SafeNormal = PlaneNormal.IsNearlyZero() ? FVector::UpVector : PlaneNormal.GetSafeNormal();
		const FVector SafeForward = CutForward.IsNearlyZero() ? FVector::ForwardVector : CutForward.GetSafeNormal();
		FVector TumbleAxis = FVector::CrossProduct(SafeNormal, SafeForward).GetSafeNormal();
		if (TumbleAxis.IsNearlyZero())
		{
			TumbleAxis = FVector::RightVector;
		}

		for (Chaos::FPBDRigidClusteredParticleHandle* ClusterParent : ActiveClusters)
		{
			const TArray<Chaos::FPBDRigidParticleHandle*>* ChildrenPtr = ChildrenMap.Find(ClusterParent);
			if (ChildrenPtr == nullptr || ChildrenPtr->Num() <= 1)
			{
				continue;
			}

			const int32 InitialIslandCount = CountConnectedIslandsInCluster(*ChildrenPtr, ClusterParent);
			TArray<uint32> ClusterSeveredPairs;
			const int32 SeveredCount = SeverEdgesInClusterFn(ClusterParent, *ChildrenPtr, RigidClustering, ClusterSeveredPairs, OutSeamCrossPoints);
			if (SeveredCount <= 0)
			{
				continue;
			}

			OutSeveredEdgePairs.Append(ClusterSeveredPairs);

			const int32 FinalIslandCount = CountConnectedIslandsInCluster(*ChildrenPtr, ClusterParent);
			if (FinalIslandCount <= InitialIslandCount)
			{
				// 本刀未形成新连通岛：已断开的连接永久保留等待后续补刀围合/切穿，不炸碎任何碎块
				continue;
			}

			const Chaos::FRealSingle SavedInternalStrain = ClusterParent->GetInternalStrains();
			const int32 ParentUniqueIdx = ClusterParent->UniqueIdx().IsValid() ? ClusterParent->UniqueIdx().Idx : INDEX_NONE;
			FChaosTrackedDebrisTimeState ParentTimeState;
			const bool bParentWasTimeDilated = TimeDilationRegistry.IsValid()
				&& TimeDilationRegistry->ConsumeParentTimeState_Internal(ParentUniqueIdx, ParentTimeState);
			if (bParentWasTimeDilated)
			{
				// 在集群分裂前还原父集群原始重力与阻尼标记，防止 Chaos 新建内部子集群时继承慢动作期间临时关闭的 GravityEnabled=false
				ClusterParent->SetGravityEnabled(ParentTimeState.bWasGravityEnabled);
				ClusterParent->SetLinearEtherDrag(ParentTimeState.SavedLinearDrag);
				ClusterParent->SetAngularEtherDrag(ParentTimeState.SavedAngularDrag);
				ClusterParent->SetSleepThresholdMultiplier(ParentTimeState.SavedSleepThresholdMultiplier);
			}
			Proxy->CreateChildrenGeometry_Internal();

			TSet<Chaos::FPBDRigidParticleHandle*> ActivatedHandles =
				RigidClustering.HandleConnectivityOnReleaseClusterParticle(ClusterParent, /*bCreateNewClusters=*/true);

			TArray<Chaos::FPBDRigidClusteredParticleHandle*> SplitTopLevelSiblings;
			SplitTopLevelSiblings.Reserve(ActivatedHandles.Num());

			for (Chaos::FPBDRigidParticleHandle* ActivatedHandle : ActivatedHandles)
			{
				Chaos::FPBDRigidClusteredParticleHandle* Clustered = ActivatedHandle ? ActivatedHandle->CastToClustered() : nullptr;
				if (Clustered == nullptr || Clustered->Parent() != nullptr)
				{
					continue;
				}

				if (Clustered->InternalCluster() && Clustered->GetInternalStrains() <= 0.0f)
				{
					RigidClustering.SetInternalStrain(Clustered, SavedInternalStrain);
				}

				Chaos::UpdateKinematicProperties(Clustered, ChildrenMap, *Evolution);
				Clustered->SetPreObjectStateLowLevel(Clustered->ObjectState());
				SplitTopLevelSiblings.Add(Clustered);

				if (Clustered->IsDynamic())
				{
					ApplyDynamicClusterPhysicsLimits_Internal(Clustered, PhysicsLimits);
					if (bParentWasTimeDilated)
					{
						Clustered->SetGravityEnabled(ParentTimeState.bWasGravityEnabled);
					}
					if (PhysicsLimits.bDetachedDebrisStaticSurfaceOnly)
					{
						ApplyStaticSurfaceOnlyFilterToParticle_Internal(Clustered, ChildrenMap, Evolution);
					}
					if (Clustered->IsSleeping())
					{
						Evolution->WakeParticle(Clustered);
					}

					const FVector ClusterWorldPos(Clustered->GetX());
					const double SideSign = (FVector::DotProduct(ClusterWorldPos - PlaneOrigin, SafeNormal) >= 0.0) ? 1.0 : -1.0;
					const FVector SlideVelocity = SafeForward * ShearSlideSpeed + SafeNormal * (SideSign * SeparationSpeed);
					const FVector TumbleAngularVel = TumbleAxis * (SideSign * TumbleSpeedRad);

					const FVector BaseLinearVel = bParentWasTimeDilated ? FVector(ParentTimeState.RealLinearVelocity) : FVector(Clustered->GetV());
					FVector NewLinearVel = BaseLinearVel + SlideVelocity;
					const double MaxLinSpeed = static_cast<double>(PhysicsLimits.MaxLinearSpeed);
					if (NewLinearVel.SizeSquared() > FMath::Square(MaxLinSpeed))
					{
						NewLinearVel = NewLinearVel.GetSafeNormal() * MaxLinSpeed;
					}

					const FVector BaseAngularVel = bParentWasTimeDilated ? FVector(ParentTimeState.RealAngularVelocity) : FVector(Clustered->GetW());
					FVector NewAngularVel = BaseAngularVel + TumbleAngularVel;
					const double MaxAngSpeed = static_cast<double>(PhysicsLimits.MaxAngularSpeedRad);
					if (NewAngularVel.SizeSquared() > FMath::Square(MaxAngSpeed))
					{
						NewAngularVel = NewAngularVel.GetSafeNormal() * MaxAngSpeed;
					}

					Clustered->SetV(NewLinearVel);
					Clustered->SetW(NewAngularVel);

					if (TimeDilationRegistry.IsValid() && Clustered->UniqueIdx().IsValid())
					{
						TimeDilationRegistry->RegisterDetachedParticle_Internal(
							Clustered->UniqueIdx().Idx,
							NewLinearVel,
							NewAngularVel,
							CutServerTime,
							/*bHasExplicitVelocity=*/true);
					}

					TSet<int32> ClusterSeenLeaves;
					TArray<int32> ClusterLeaves;
					CollectDetachedLeafTransformIndices_Internal(
						Proxy,
						Clustered,
						ChildrenMap,
						ClusterSeenLeaves,
						ClusterLeaves);

					for (const int32 LeafIdx : ClusterLeaves)
					{
						bool bAlreadyGlobalSeen = false;
						SeenDetachedIndices.Add(LeafIdx, &bAlreadyGlobalSeen);
						if (!bAlreadyGlobalSeen)
						{
							OutDetachedTransformIndices.Add(LeafIdx);
						}
					}

					if (!ClusterLeaves.IsEmpty())
					{
						OutDetachedClusterLeafGroups.Add(MoveTemp(ClusterLeaves));
					}
				}
			}

			RigidClustering.DisableCluster(ClusterParent);

			if (!PhysicsLimits.bDetachedDebrisStaticSurfaceOnly && SlidePairRegistry.IsValid())
			{
				SlidePairRegistry->RegisterSplitSiblings_Internal(
					SplitTopLevelSiblings,
					ParentUniqueIdx,
					PlaneOrigin,
					SafeNormal,
					CurrentSimTime,
					SeamSlideAssistDuration,
					SeamSupportNormalMinDot);
			}

			bOutDidSplitAnyCluster = true;
		}
	}
}

void UChaosSlashDestructionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PendingCutResults = MakeShared<TQueue<FPendingCutGameThreadResult, EQueueMode::Mpsc>, ESPMode::ThreadSafe>();
	SlidePairRegistry = MakeShared<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe>();
	DebrisTimeDilationRegistry = MakeShared<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe>();
	SlidePairRegistry->TimeDilationRegistry = DebrisTimeDilationRegistry;
}

void UChaosSlashDestructionSubsystem::Deinitialize()
{
	StopSmallClusterCleanupTicker();
	StopDebrisTimeDilationTicker();
	PendingSmallClusterRemovals.Reset();
	AutoRemovedSmallClusterCount = 0;

	if (SlideContactModifier != nullptr && RegisteredSlideSolver != nullptr)
	{
		UWorld* World = GetWorld();
		FPhysScene* PhysScene = (World != nullptr) ? World->GetPhysicsScene() : nullptr;
		if (PhysScene != nullptr && PhysScene->GetSolver() == RegisteredSlideSolver)
		{
			RegisteredSlideSolver->UnregisterAndFreeSimCallbackObject_External(SlideContactModifier);
		}
	}
	SlideContactModifier = nullptr;
	RegisteredSlideSolver = nullptr;
	SlidePairRegistry.Reset();

	if (DebrisTimeDilationCallback != nullptr && RegisteredTimeDilationSolver != nullptr)
	{
		UWorld* World = GetWorld();
		FPhysScene* PhysScene = (World != nullptr) ? World->GetPhysicsScene() : nullptr;
		if (PhysScene != nullptr && PhysScene->GetSolver() == RegisteredTimeDilationSolver)
		{
			RegisteredTimeDilationSolver->UnregisterAndFreeSimCallbackObject_External(DebrisTimeDilationCallback);
		}
	}
	DebrisTimeDilationCallback = nullptr;
	RegisteredTimeDilationSolver = nullptr;
	DebrisTimeDilationRegistry.Reset();
	CurrentDebrisTimeDilationState = FChaosDebrisTimeDilationState();
	LastSyncedNiagaraTimeScale = 1.0f;

	for (TPair<TWeakObjectPtr<UNiagaraSystem>, FSecondaryDebrisComponentPool>& PoolEntry : PooledDebrisComponents)
	{
		for (TWeakObjectPtr<UNiagaraComponent>& WeakComp : PoolEntry.Value.Components)
		{
			if (UNiagaraComponent* NiagaraComp = WeakComp.Get(); IsValid(NiagaraComp))
			{
				NiagaraComp->DeactivateImmediate();
				NiagaraComp->DestroyComponent();
			}
		}
	}
	PooledDebrisComponents.Reset();
	LastDispatchedDebrisComponent.Reset();

	if (AActor* HostActor = DebrisPoolHostActor.Get(); IsValid(HostActor))
	{
		HostActor->Destroy();
	}
	DebrisPoolHostActor.Reset();

	if (PendingCutResults.IsValid())
	{
		PendingCutResults->Empty();
		PendingCutResults.Reset();
	}
	DispatchedSlashFieldCount = 0;
	DispatchedSecondaryDebrisBurstCount = 0;
	DispatchedGPUPhysicsFieldCount = 0;
	DebrisBurstsThisFrame = 0;
	LastDebrisBurstFrameCounter = 0;

	Super::Deinitialize();
}

TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> UChaosSlashDestructionSubsystem::EnsureSlideContactModifier(Chaos::FPBDRigidsSolver* Solver)
{
	if (Solver == nullptr || !SlidePairRegistry.IsValid())
	{
		return nullptr;
	}

	if (SlideContactModifier == nullptr || RegisteredSlideSolver != Solver)
	{
		if (SlideContactModifier != nullptr && RegisteredSlideSolver != nullptr)
		{
			UWorld* World = GetWorld();
			FPhysScene* PhysScene = (World != nullptr) ? World->GetPhysicsScene() : nullptr;
			if (PhysScene != nullptr && PhysScene->GetSolver() == RegisteredSlideSolver)
			{
				RegisteredSlideSolver->UnregisterAndFreeSimCallbackObject_External(SlideContactModifier);
			}
		}

		SlideContactModifier = Solver->CreateAndRegisterSimCallbackObject_External<FChaosSlashSlideContactModifier>(
			SlidePairRegistry.ToSharedRef());
		RegisteredSlideSolver = Solver;
	}

	return SlidePairRegistry;
}

bool UChaosSlashDestructionSubsystem::ComputeOrientedSlashBoxTransform(
	const FWorldBoundedSlash& WorldSlash,
	const float BladeThicknessCm,
	FTransform& OutBoxTransform,
	FVector& OutBoxHalfExtents)
{
	const FVector PlaneNormal = WorldSlash.PlaneNormal.GetSafeNormal();
	FVector CutForward = WorldSlash.CutForward.GetSafeNormal();
	if (PlaneNormal.IsNearlyZero() || CutForward.IsNearlyZero())
	{
		return false;
	}

	// 将前向推进轴严格正交投影至切平面内
	CutForward = (CutForward - PlaneNormal * FVector::DotProduct(CutForward, PlaneNormal)).GetSafeNormal();
	if (CutForward.IsNearlyZero())
	{
		return false;
	}

	const double SafeDepth = FMath::Max(static_cast<double>(WorldSlash.DepthCm), 20.0) + EntryBackPaddingCm;
	const double SafeFullWidth = FMath::Max(static_cast<double>(WorldSlash.HalfWidthCm) * 2.0, 20.0);
	const double SafeThickness = FMath::Max(static_cast<double>(BladeThicknessCm), 10.0);

	// 局部 X = CutForward（深度）、局部 Z = PlaneNormal（切面法线）、局部 Y = 挥砍宽度轴
	const FMatrix RotationMatrix = FRotationMatrix::MakeFromXZ(CutForward, PlaneNormal);
	const FQuat BoxRotation(RotationMatrix);
	const FVector BoxCenter = WorldSlash.CutOrigin + CutForward * ((SafeDepth - 2.0 * EntryBackPaddingCm) * 0.5);
	const FVector BoxScale(
		SafeDepth / BoxFalloffUnitSizeCm,
		SafeFullWidth / BoxFalloffUnitSizeCm,
		SafeThickness / BoxFalloffUnitSizeCm);

	OutBoxTransform = FTransform(BoxRotation, BoxCenter, BoxScale);
	OutBoxHalfExtents = FVector(SafeDepth * 0.5, SafeFullWidth * 0.5, SafeThickness * 0.5);
	return true;
}

bool UChaosSlashDestructionSubsystem::DoesConnectionCrossBoundedSlash(
	const FTransform& SlashInverseTransform,
	const FVector& SlashHalfExtents,
	const double EdgePaddingCm,
	const FVector& WorldPosA,
	const FVector& WorldPosB)
{
	const FVector LocalA = SlashInverseTransform.TransformPosition(WorldPosA);
	const FVector LocalB = SlashInverseTransform.TransformPosition(WorldPosB);

	// 端点位于切面同侧时保持集群内部完整连通，绝不断开
	const bool bSideA = (LocalA.Z >= 0.0);
	const bool bSideB = (LocalB.Z >= 0.0);
	if (bSideA == bSideB)
	{
		return false;
	}

	const double DeltaZ = LocalB.Z - LocalA.Z;
	const double Alpha = (FMath::Abs(DeltaZ) > UE_SMALL_NUMBER)
		? FMath::Clamp(-LocalA.Z / DeltaZ, 0.0, 1.0)
		: 0.5;
	const FVector CrossLocal = FMath::Lerp(LocalA, LocalB, Alpha);

	const double SafePadding = FMath::Max(EdgePaddingCm, 0.0);
	return (FMath::Abs(CrossLocal.X) <= (SlashHalfExtents.X + SafePadding))
		&& (FMath::Abs(CrossLocal.Y) <= (SlashHalfExtents.Y + SafePadding));
}

void UChaosSlashDestructionSubsystem::FilterIsolatedBoundarySlivers(
	const int32 NumNodes,
	const TArray<TPair<int32, int32>>& AllEdges,
	const TBitArray<>& AnchoredNodes,
	const TSet<uint32>& CandidateCutEdges,
	TSet<uint32>& OutFinalCutEdges)
{
	OutFinalCutEdges = CandidateCutEdges;
	if (NumNodes <= 2 || CandidateCutEdges.IsEmpty())
	{
		return;
	}

	TArray<TArray<int32>> KeptAdjacency;
	KeptAdjacency.SetNum(NumNodes);
	TArray<TArray<int32>> CutAdjacency;
	CutAdjacency.SetNum(NumNodes);

	for (const TPair<int32, int32>& Edge : AllEdges)
	{
		const int32 A = Edge.Key;
		const int32 B = Edge.Value;
		if (A < 0 || A >= NumNodes || B < 0 || B >= NumNodes || A == B)
		{
			continue;
		}

		const uint32 Packed = FChaosConnectionCutRecord::PackEdgePair(A, B);
		if (CandidateCutEdges.Contains(Packed))
		{
			CutAdjacency[A].AddUnique(B);
			CutAdjacency[B].AddUnique(A);
		}
		else
		{
			KeptAdjacency[A].AddUnique(B);
			KeptAdjacency[B].AddUnique(A);
		}
	}

	TArray<int32> NodeToIsland;
	NodeToIsland.Init(INDEX_NONE, NumNodes);
	TArray<TArray<int32>> Islands;
	TArray<bool> IslandHasAnchored;
	TArray<int32> Stack;
	Stack.Reserve(NumNodes);

	for (int32 StartNode = 0; StartNode < NumNodes; ++StartNode)
	{
		if (NodeToIsland[StartNode] != INDEX_NONE)
		{
			continue;
		}

		const int32 IslandId = Islands.Num();
		TArray<int32>& Members = Islands.AddDefaulted_GetRef();
		bool bHasAnchored = false;

		NodeToIsland[StartNode] = IslandId;
		Stack.Reset();
		Stack.Add(StartNode);

		while (!Stack.IsEmpty())
		{
			const int32 Curr = Stack.Pop(EAllowShrinking::No);
			Members.Add(Curr);
			if (AnchoredNodes.IsValidIndex(Curr) && AnchoredNodes[Curr])
			{
				bHasAnchored = true;
			}

			for (const int32 Next : KeptAdjacency[Curr])
			{
				if (NodeToIsland[Next] == INDEX_NONE)
				{
					NodeToIsland[Next] = IslandId;
					Stack.Add(Next);
				}
			}
		}

		IslandHasAnchored.Add(bHasAnchored);
	}

	if (Islands.Num() <= 2)
	{
		return;
	}

	for (int32 IslandId = 0; IslandId < Islands.Num(); ++IslandId)
	{
		if (Islands[IslandId].Num() != 1)
		{
			continue;
		}

		const int32 SoloNode = Islands[IslandId][0];
		if (CutAdjacency[SoloNode].IsEmpty())
		{
			continue;
		}

		const bool bSoloAnchored = AnchoredNodes.IsValidIndex(SoloNode) && AnchoredNodes[SoloNode];
		TMap<int32, int32> NeighborIslandEdgeCounts;

		for (const int32 Neighbor : CutAdjacency[SoloNode])
		{
			const int32 NeighborIsland = NodeToIsland[Neighbor];
			if (NeighborIsland == INDEX_NONE || NeighborIsland == IslandId || Islands[NeighborIsland].Num() < 2)
			{
				continue;
			}

			// 锚定单块禁止并入非锚定动态主岛，避免误锁死整块脱离大块
			if (bSoloAnchored && !IslandHasAnchored[NeighborIsland])
			{
				continue;
			}

			NeighborIslandEdgeCounts.FindOrAdd(NeighborIsland) += 1;
		}

		int32 BestIsland = INDEX_NONE;
		int32 BestEdgeCount = 0;
		int32 BestMemberCount = 0;

		for (const TPair<int32, int32>& Candidate : NeighborIslandEdgeCounts)
		{
			const int32 CandidateIsland = Candidate.Key;
			const int32 EdgeCount = Candidate.Value;
			const int32 MemberCount = Islands[CandidateIsland].Num();

			const bool bBetter = (BestIsland == INDEX_NONE)
				|| (EdgeCount > BestEdgeCount)
				|| (EdgeCount == BestEdgeCount && MemberCount > BestMemberCount)
				|| (EdgeCount == BestEdgeCount && MemberCount == BestMemberCount && CandidateIsland < BestIsland);
			if (bBetter)
			{
				BestIsland = CandidateIsland;
				BestEdgeCount = EdgeCount;
				BestMemberCount = MemberCount;
			}
		}

		if (BestIsland != INDEX_NONE)
		{
			for (const int32 Neighbor : CutAdjacency[SoloNode])
			{
				if (NodeToIsland[Neighbor] == BestIsland)
				{
					OutFinalCutEdges.Remove(FChaosConnectionCutRecord::PackEdgePair(SoloNode, Neighbor));
				}
			}
		}
	}
}

bool UChaosSlashDestructionSubsystem::ComputeSeveredSeamBounds(
	const FVector& PlaneOrigin,
	const FVector& PlaneNormal,
	const FVector& CutForward,
	const TConstArrayView<FVector> SeamCrossPoints,
	const float MaxHalfWidthCm,
	const float MaxHalfDepthCm,
	FVector& OutSeamCenter,
	float& OutHalfWidthCm,
	float& OutHalfDepthCm)
{
	if (SeamCrossPoints.IsEmpty())
	{
		return false;
	}

	const FVector SafeNormal = PlaneNormal.IsNearlyZero() ? FVector::UpVector : PlaneNormal.GetSafeNormal();
	FVector SafeForward = CutForward.IsNearlyZero() ? FVector::ForwardVector : CutForward.GetSafeNormal();
	SafeForward = (SafeForward - SafeNormal * FVector::DotProduct(SafeForward, SafeNormal)).GetSafeNormal();
	if (SafeForward.IsNearlyZero())
	{
		SafeForward = FVector::VectorPlaneProject(FVector::ForwardVector, SafeNormal).GetSafeNormal();
		if (SafeForward.IsNearlyZero())
		{
			SafeForward = FVector::RightVector;
		}
	}
	const FVector SafeLateral = FVector::CrossProduct(SafeNormal, SafeForward).GetSafeNormal();

	double MinX = TNumericLimits<double>::Max();
	double MaxX = TNumericLimits<double>::Lowest();
	double MinY = TNumericLimits<double>::Max();
	double MaxY = TNumericLimits<double>::Lowest();

	for (const FVector& Point : SeamCrossPoints)
	{
		const FVector Rel = Point - PlaneOrigin;
		const double ProjX = FVector::DotProduct(Rel, SafeForward);
		const double ProjY = FVector::DotProduct(Rel, SafeLateral);
		MinX = FMath::Min(MinX, ProjX);
		MaxX = FMath::Max(MaxX, ProjX);
		MinY = FMath::Min(MinY, ProjY);
		MaxY = FMath::Max(MaxY, ProjY);
	}

	const double MidX = 0.5 * (MinX + MaxX);
	const double MidY = 0.5 * (MinY + MaxY);
	OutSeamCenter = PlaneOrigin + SafeForward * MidX + SafeLateral * MidY;

	const float ClampedMaxDepth = FMath::Max(MaxHalfDepthCm, MinSeamHalfExtentCm);
	const float ClampedMaxWidth = FMath::Max(MaxHalfWidthCm, MinSeamHalfExtentCm);
	OutHalfDepthCm = FMath::Clamp(static_cast<float>(0.5 * (MaxX - MinX)) + SeamBoundsEdgePaddingCm, MinSeamHalfExtentCm, ClampedMaxDepth);
	OutHalfWidthCm = FMath::Clamp(static_cast<float>(0.5 * (MaxY - MinY)) + SeamBoundsEdgePaddingCm, MinSeamHalfExtentCm, ClampedMaxWidth);
	return true;
}

void UChaosSlashDestructionSubsystem::ApplyReplicatedConnectionCutToComponent(
	UGeometryCollectionComponent* GCComp,
	const FChaosConnectionCutRecord& CutRecord)
{
	if (!IsValid(GCComp) || CutRecord.SeveredEdgePairs.IsEmpty())
	{
		return;
	}

	FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy();
	if (Proxy == nullptr)
	{
		return;
	}

	Chaos::FPBDRigidsSolver* Solver = Proxy->GetSolver<Chaos::FPBDRigidsSolver>();
	if (Solver == nullptr)
	{
		return;
	}

	TSet<uint32> TargetEdges;
	TargetEdges.Reserve(CutRecord.SeveredEdgePairs.Num());
	for (const uint32 PackedEdge : CutRecord.SeveredEdgePairs)
	{
		TargetEdges.Add(PackedEdge);
	}

	const FVector PlaneOrigin(CutRecord.PlaneOrigin);
	const FVector PlaneNormal = FVector(CutRecord.PlaneNormal).GetSafeNormal();
	const FVector CutForward = FVector(CutRecord.CutForward).GetSafeNormal();
	const double ShearSpeed = static_cast<double>(CutRecord.ShearSlideSpeed);
	const double SeparationSpeed = static_cast<double>(CutRecord.SeparationSpeed);
	const double TumbleSpeed = static_cast<double>(CutRecord.TumbleSpeedRad);

	UWorld* World = GCComp->GetWorld();
	UChaosSlashDestructionSubsystem* Subsystem = (World != nullptr) ? World->GetSubsystem<UChaosSlashDestructionSubsystem>() : nullptr;
	const UChaosDestructionProfile* Profile = (Subsystem != nullptr)
		? Subsystem->ResolveEffectiveProfile(nullptr)
		: GetDefault<UChaosDestructionProfile>();
	const TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> SlideRegistry = (Subsystem != nullptr)
		? Subsystem->EnsureSlideContactModifier(Solver)
		: nullptr;
	const TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> TimeDilationReg = (Subsystem != nullptr)
		? Subsystem->EnsureDebrisTimeDilationCallback(Solver)
		: nullptr;
	const double CutServerTime = (Subsystem != nullptr)
		? Subsystem->GetAuthoritativeServerWorldTime()
		: ((World != nullptr) ? World->GetTimeSeconds() : 0.0);
	const Chaos::FReal SeamSlideAssistDuration = static_cast<Chaos::FReal>((Profile != nullptr) ? Profile->SeamSlideAssistDuration : 0.85f);
	const Chaos::FReal SeamSupportNormalMinDot = static_cast<Chaos::FReal>((Profile != nullptr) ? Profile->SeamSupportNormalMinDot : 0.25f);
	const FChaosDynamicClusterPhysicsLimits PhysicsLimits = FChaosDynamicClusterPhysicsLimits::FromProfile(Profile);
	TWeakObjectPtr<UChaosSlashDestructionSubsystem> WeakSubsystem(Subsystem);
	TSharedPtr<TQueue<FPendingCutGameThreadResult, EQueueMode::Mpsc>, ESPMode::ThreadSafe> SharedResultQueue =
		(Subsystem != nullptr) ? Subsystem->PendingCutResults : nullptr;
	TWeakObjectPtr<AChaosDestructibleActor> WeakDestructibleActor(Cast<AChaosDestructibleActor>(GCComp->GetOwner()));
	TWeakObjectPtr<UGeometryCollectionComponent> WeakGCComp(GCComp);

	EPhysicalSurface SurfaceType = SurfaceType_Default;
	if (const UGeometryCollection* RestCollection = GCComp->GetRestCollection())
	{
		if (const UPhysicalMaterial* PhysMat = RestCollection->PhysicsMaterial.Get())
		{
			SurfaceType = UPhysicalMaterial::DetermineSurfaceType(PhysMat);
		}
	}

	Solver->EnqueueCommandImmediate([Proxy, Solver, SlideRegistry, TimeDilationReg, CutServerTime, WeakSubsystem, SharedResultQueue, WeakDestructibleActor, WeakGCComp,
		TargetEdges = MoveTemp(TargetEdges), PlaneOrigin, PlaneNormal, CutForward, ShearSpeed, SeparationSpeed, TumbleSpeed,
		PhysicsLimits, SeamSlideAssistDuration, SeamSupportNormalMinDot, SurfaceType]()
	{
		Chaos::FPBDRigidsEvolution* Evolution = Solver->GetEvolution();
		if (Evolution == nullptr)
		{
			return;
		}

		TArray<uint32> UnusedSevered;
		TArray<int32> DetachedTransformIndices;
		TArray<TArray<int32>> DetachedClusterLeafGroups;
		TArray<FVector> SeamCrossPoints;
		bool bDidSplit = false;
		ExecuteConnectionCutOnProxy_Internal(
			Proxy,
			Evolution,
			PlaneOrigin,
			PlaneNormal,
			CutForward,
			ShearSpeed,
			SeparationSpeed,
			TumbleSpeed,
			PhysicsLimits,
			SlideRegistry,
			TimeDilationReg,
			Solver->GetSolverTime(),
			CutServerTime,
			SeamSlideAssistDuration,
			SeamSupportNormalMinDot,
			[Proxy, &TargetEdges, PlaneOrigin, PlaneNormal](
				Chaos::FPBDRigidClusteredParticleHandle* ClusterParent,
				const TArray<Chaos::FPBDRigidParticleHandle*>& Children,
				Chaos::FRigidClustering& RigidClustering,
				TArray<uint32>& OutClusterSevered,
				TArray<FVector>& InOutSeamCrossPoints) -> int32
			{
				const Chaos::FRigidTransform3 ParentWorldTM(ClusterParent->GetP(), ClusterParent->GetQ());
				const FVector SafeNormal = PlaneNormal.IsNearlyZero() ? FVector::UpVector : PlaneNormal.GetSafeNormal();
				TSet<uint32> RecordedCrossEdges;
				int32 SeveredCount = 0;
				for (Chaos::FPBDRigidParticleHandle* Child : Children)
				{
					Chaos::FPBDRigidClusteredParticleHandle* ClusteredA = Child ? Child->CastToClustered() : nullptr;
					if (ClusteredA == nullptr)
					{
						continue;
					}

					const int32 IdxA = Proxy->GetTransformGroupIndexFromHandle(ClusteredA);
					if (IdxA == INDEX_NONE)
					{
						continue;
					}

					const FVector PosA((ClusteredA->ChildToParent() * ParentWorldTM).GetTranslation());

					RigidClustering.RemoveFilteredNodeConnections(ClusteredA, [&](const Chaos::TConnectivityEdge<Chaos::FReal>& Edge) -> bool
					{
						const Chaos::FPBDRigidClusteredParticleHandle* Sibling = Edge.Sibling ? Edge.Sibling->CastToClustered() : nullptr;
						if (Sibling == nullptr || Sibling->Parent() != ClusterParent)
						{
							return false;
						}

						const int32 IdxB = Proxy->GetTransformGroupIndexFromHandle(Sibling);
						if (IdxB == INDEX_NONE)
						{
							return false;
						}

						const uint32 Packed = FChaosConnectionCutRecord::PackEdgePair(IdxA, IdxB);
						if (!TargetEdges.Contains(Packed))
						{
							return false;
						}

						bool bAlreadyCrossed = false;
						RecordedCrossEdges.Add(Packed, &bAlreadyCrossed);
						if (!bAlreadyCrossed)
						{
							const FVector PosB((Sibling->ChildToParent() * ParentWorldTM).GetTranslation());
							InOutSeamCrossPoints.Add(ComputeEdgePlaneCrossingWorld(PosA, PosB, PlaneOrigin, SafeNormal));
						}

						OutClusterSevered.Add(Packed);
						++SeveredCount;
						return true;
					});
				}
				return SeveredCount;
			},
			UnusedSevered,
			DetachedTransformIndices,
			DetachedClusterLeafGroups,
			SeamCrossPoints,
			bDidSplit);

		if ((!DetachedTransformIndices.IsEmpty() || !UnusedSevered.IsEmpty()) && SharedResultQueue.IsValid())
		{
			FPendingCutGameThreadResult ReplayResult;
			ReplayResult.TargetActor = WeakDestructibleActor;
			ReplayResult.TargetGCComp = WeakGCComp;
			ReplayResult.SeveredEdgePairs = MoveTemp(UnusedSevered);
			ReplayResult.DetachedTransformIndices = MoveTemp(DetachedTransformIndices);
			ReplayResult.DetachedDynamicClusters.Reserve(DetachedClusterLeafGroups.Num());
			for (TArray<int32>& LeafGroup : DetachedClusterLeafGroups)
			{
				FDetachedDynamicClusterInfo& ClusterInfo = ReplayResult.DetachedDynamicClusters.AddDefaulted_GetRef();
				ClusterInfo.LeafTransformIndices = MoveTemp(LeafGroup);
			}
			ReplayResult.PlaneOrigin = PlaneOrigin;
			ReplayResult.PlaneNormal = PlaneNormal;
			ReplayResult.CutForward = CutForward;
			ReplayResult.bHasPreciseSeamBounds = ComputeSeveredSeamBounds(
				PlaneOrigin,
				PlaneNormal,
				CutForward,
				SeamCrossPoints,
				1200.0f,
				1200.0f,
				ReplayResult.SeamCenter,
				ReplayResult.HalfWidthCm,
				ReplayResult.HalfDepthCm);
			ReplayResult.ShearSlideSpeed = static_cast<float>(ShearSpeed);
			ReplayResult.SeparationSpeed = static_cast<float>(SeparationSpeed);
			ReplayResult.TumbleSpeedRad = static_cast<float>(TumbleSpeed);
			ReplayResult.SurfaceType = SurfaceType;
			ReplayResult.bFromReplicatedReplay = true;
			ReplayResult.bDidSplitAnyCluster = bDidSplit;

			SharedResultQueue->Enqueue(MoveTemp(ReplayResult));

			AsyncTask(ENamedThreads::GameThread, [WeakSubsystem]()
			{
				if (UChaosSlashDestructionSubsystem* GTSubsystem = WeakSubsystem.Get())
				{
					GTSubsystem->FlushPendingCutResults();
				}
			});
		}
	});
}

bool UChaosSlashDestructionSubsystem::ApplySlashField(
	const FWorldBoundedSlash& WorldSlash,
	const TArray<AActor*>& HitActors,
	const TArray<FChaosSlashDirectHit>& DirectHits,
	const UChaosDestructionProfile* ProfileOverride)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_Client)
	{
		return false;
	}

	FlushPendingCutResults();

	const UChaosDestructionProfile* Profile = ResolveEffectiveProfile(ProfileOverride);
	const float BaseThickness = (WorldSlash.BladeThicknessCm > 0.0f)
		? WorldSlash.BladeThicknessCm
		: ((Profile != nullptr) ? Profile->DefaultBladeThicknessCm : 55.0f);
	const float EffectiveThickness = WorldSlash.bCanCollapseSkyscrapers
		? (BaseThickness * ((Profile != nullptr) ? Profile->SkyscraperCollapseThicknessMultiplier : 3.0f))
		: BaseThickness;

	FTransform BoxTransform = FTransform::Identity;
	FVector BoxHalfExtents = FVector::ZeroVector;
	if (!ComputeOrientedSlashBoxTransform(WorldSlash, EffectiveThickness, BoxTransform, BoxHalfExtents))
	{
		return false;
	}

	// 1. 唤醒射线实际命中的可破坏 Actor 的网络休眠状态，确保后续断连与集群运动立刻同步
	for (AActor* HitActor : HitActors)
	{
		if (IsValid(HitActor) && HitActor->HasAuthority())
		{
			HitActor->FlushNetDormancy();
			HitActor->ForceNetUpdate();
		}
	}

	// 2. 仅当技能显式具备断楼权限时，解除受击摩天楼切口及以上楼层的结构锚定
	if (WorldSlash.bCanCollapseSkyscrapers)
	{
		ReleaseSkyscraperUpperAnchorsIfAuthorized(WorldSlash, HitActors);
	}

	// 3. 在物理线程仅对射线实际命中的 GeometryCollection 执行切口附近连接边最小割
	DispatchConnectionCutToTargets(
		WorldSlash,
		BoxTransform,
		BoxHalfExtents,
		Profile,
		HitActors,
		DirectHits);

	// 4. 向世界 GPU PhysicsField 提交本次斩击的瞬态定向速度场，驱动飞行中的 GPU 二级碎屑响应斩击风压
	const float FieldImpulseMultiplier = (Profile != nullptr) ? Profile->GPUPhysicsFieldImpulseMultiplier : 1.0f;
	if (FieldImpulseMultiplier > 0.0f)
	{
		const float BoundsPad = (Profile != nullptr) ? Profile->GPUPhysicsFieldBoundsPaddingCm : 80.0f;
		const FVector PaddedScale(
			(BoxHalfExtents.X * 2.0 + BoundsPad * 2.0) / BoxFalloffUnitSizeCm,
			(BoxHalfExtents.Y * 2.0 + BoundsPad * 2.0) / BoxFalloffUnitSizeCm,
			(BoxHalfExtents.Z * 2.0 + BoundsPad * 2.0) / BoxFalloffUnitSizeCm);
		const FTransform GPUFieldBoxTM(BoxTransform.GetRotation(), BoxTransform.GetLocation(), PaddedScale);
		const FVector SlashForward = BoxTransform.GetRotation().GetAxisX().GetSafeNormal();
		const FVector FieldVelocity = SlashForward * (static_cast<double>(WorldSlash.ShearSlideSpeed) * static_cast<double>(FieldImpulseMultiplier));
		SubmitTransientGPUPhysicsField(GPUFieldBoxTM, FieldVelocity);
	}

	LastDispatchedBoxTransform = BoxTransform;
	++DispatchedSlashFieldCount;

#if ENABLE_DRAW_DEBUG
	if (ChaosSlashConsoleVariables::DrawChaosFieldBoxDuration > 0.0f)
	{
		DrawDebugBox(
			World,
			BoxTransform.GetLocation(),
			BoxHalfExtents,
			BoxTransform.GetRotation(),
			FColor::Cyan,
			false,
			ChaosSlashConsoleVariables::DrawChaosFieldBoxDuration,
			0,
			2.5f);
	}
#endif

	UE_LOGF(LogChaosSlashDestruction, Verbose,
		"Dispatched Chaos connection cut #%d. Depth=%.0f Width=%.0f Targets=%d DirectHits=%d CollapseAuth=%d",
		DispatchedSlashFieldCount, BoxHalfExtents.X * 2.0, BoxHalfExtents.Y * 2.0,
		HitActors.Num(), DirectHits.Num(), WorldSlash.bCanCollapseSkyscrapers ? 1 : 0);

	return true;
}

void UChaosSlashDestructionSubsystem::FlushPendingCutResults()
{
	if (!PendingCutResults.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	ASlashScarManager* ScarManager = (World != nullptr) ? ASlashScarManager::FindInWorld(World) : nullptr;
	const UChaosDestructionProfile* EffectiveProfile = ResolveEffectiveProfile(nullptr);

	FPendingCutGameThreadResult Result;
	while (PendingCutResults->Dequeue(Result))
	{
		if (AChaosDestructibleActor* DestructibleActor = Result.TargetActor.Get())
		{
			if (!Result.bFromReplicatedReplay && DestructibleActor->HasAuthority() && !Result.SeveredEdgePairs.IsEmpty())
			{
				DestructibleActor->RecordAuthoritativeConnectionCut(
					Result.SeveredEdgePairs,
					Result.PlaneOrigin,
					Result.PlaneNormal,
					Result.CutForward,
					Result.ShearSlideSpeed,
					Result.SeparationSpeed,
					Result.TumbleSpeedRad);
			}

			if (!Result.DetachedTransformIndices.IsEmpty())
			{
				DestructibleActor->NotifyChunksDetachedFromCut(Result.DetachedTransformIndices);
			}
		}

		// 将小于配置块数阈值的脱离动态碎块集登记至自动定时平滑消失与物理禁用队列（双端本地确定性执行）
		if (!Result.DetachedDynamicClusters.IsEmpty())
		{
			UGeometryCollectionComponent* TargetGCComp = Result.TargetGCComp.Get();
			if (!IsValid(TargetGCComp))
			{
				if (AChaosDestructibleActor* DestructibleActor = Result.TargetActor.Get())
				{
					TargetGCComp = DestructibleActor->GetGeometryCollectionComponent();
				}
			}
			RegisterSmallClustersForAutoRemoval(TargetGCComp, Result.DetachedDynamicClusters, EffectiveProfile);
		}

		// 切口实际切断连接边时，在双端本地按实体真实断口中心与跨度派发 GPU 二级碎屑与烟尘（零额外网络带宽）
		if (!Result.SeveredEdgePairs.IsEmpty())
		{
			FChaosSecondaryDebrisBurst SeamBurst;
			SeamBurst.Origin = Result.bHasPreciseSeamBounds
				? Result.SeamCenter
				: (Result.bHasSurfaceScar ? Result.ScarLocation : Result.PlaneOrigin);
			SeamBurst.PlaneNormal = Result.PlaneNormal;
			SeamBurst.ShearForward = Result.CutForward;
			SeamBurst.HalfWidthCm = Result.HalfWidthCm;
			SeamBurst.HalfDepthCm = Result.HalfDepthCm;
			SeamBurst.InheritedVelocity = Result.CutForward * Result.ShearSlideSpeed;
			SeamBurst.BurstCount = 0;
			SeamBurst.DebrisScale = Result.bDidSplitAnyCluster ? 1.0f : 0.72f;
			SeamBurst.SurfaceType = Result.SurfaceType;
			SeamBurst.bFromConnectionCut = true;
			SubmitSecondaryDebrisBurst(SeamBurst, EffectiveProfile);

			if (Result.bFromReplicatedReplay && EffectiveProfile != nullptr && EffectiveProfile->GPUPhysicsFieldImpulseMultiplier > 0.0f)
			{
				const FMatrix RotMat = FRotationMatrix::MakeFromXZ(
					Result.CutForward.GetSafeNormal(),
					Result.PlaneNormal.GetSafeNormal());
				const double Pad = static_cast<double>(EffectiveProfile->GPUPhysicsFieldBoundsPaddingCm);
				const FVector Scale(
					(static_cast<double>(Result.HalfDepthCm) * 2.0 + Pad * 2.0) / BoxFalloffUnitSizeCm,
					(static_cast<double>(Result.HalfWidthCm) * 2.0 + Pad * 2.0) / BoxFalloffUnitSizeCm,
					(static_cast<double>(EffectiveProfile->DefaultBladeThicknessCm) + Pad * 2.0) / BoxFalloffUnitSizeCm);
				SubmitTransientGPUPhysicsField(
					FTransform(FQuat(RotMat), SeamBurst.Origin, Scale),
					Result.CutForward * (static_cast<double>(Result.ShearSlideSpeed) * static_cast<double>(EffectiveProfile->GPUPhysicsFieldImpulseMultiplier)));
			}
		}

		// 若本刀未将物体切分为新连通块，则在入射面留下斩痕 Decal 提示已切断局部连接
		if (!Result.bFromReplicatedReplay && !Result.bDidSplitAnyCluster && Result.bHasSurfaceScar && ScarManager != nullptr)
		{
			ScarManager->RecordSurfaceScar(
				Result.ScarLocation,
				Result.ScarNormal,
				Result.ScarAxis,
				Result.ScarLengthCm,
				Result.ScarWidthCm);
		}
	}
}

void UChaosSlashDestructionSubsystem::DispatchConnectionCutToTargets(
	const FWorldBoundedSlash& WorldSlash,
	const FTransform& BoxTransform,
	const FVector& BoxHalfExtents,
	const UChaosDestructionProfile* Profile,
	const TArray<AActor*>& HitActors,
	const TArray<FChaosSlashDirectHit>& DirectHits)
{
	// 仅收集射线实际命中的 GeometryCollection 组件，禁止用宽盒 Overlap 误伤旁侧未命中物体
	TMap<UGeometryCollectionComponent*, TArray<FChaosSlashDirectHit>> TargetComponentHits;

	for (AActor* HitActor : HitActors)
	{
		if (!IsValid(HitActor))
		{
			continue;
		}
		if (AChaosDestructibleActor* DestructibleActor = Cast<AChaosDestructibleActor>(HitActor))
		{
			if (UGeometryCollectionComponent* GCComp = DestructibleActor->GetGeometryCollectionComponent(); IsValid(GCComp))
			{
				TargetComponentHits.FindOrAdd(GCComp);
			}
			continue;
		}

		TInlineComponentArray<UGeometryCollectionComponent*> GCComponents(HitActor);
		for (UGeometryCollectionComponent* GCComp : GCComponents)
		{
			if (IsValid(GCComp))
			{
				TargetComponentHits.FindOrAdd(GCComp);
			}
		}
	}

	for (const FChaosSlashDirectHit& DirectHit : DirectHits)
	{
		UGeometryCollectionComponent* GCComp = DirectHit.GeometryCollectionComp.Get();
		if (!IsValid(GCComp))
		{
			continue;
		}
		if (AActor* OwnerActor = GCComp->GetOwner(); IsValid(OwnerActor) && OwnerActor->HasAuthority())
		{
			OwnerActor->FlushNetDormancy();
			OwnerActor->ForceNetUpdate();
		}
		TargetComponentHits.FindOrAdd(GCComp).Add(DirectHit);
	}

	if (TargetComponentHits.IsEmpty())
	{
		return;
	}

	const FTransform SlashNoScaleTM(BoxTransform.GetRotation(), BoxTransform.GetLocation());
	const FTransform SlashInvTM = SlashNoScaleTM.Inverse();
	const FBox SlashLocalBox(-BoxHalfExtents, BoxHalfExtents);
	const FVector PlaneOrigin = WorldSlash.CutOrigin;
	const FVector PlaneNormal = WorldSlash.PlaneNormal.GetSafeNormal();
	const FVector CutForward = BoxTransform.GetRotation().GetAxisX().GetSafeNormal();
	const FVector SlashLateralAxis = BoxTransform.GetRotation().GetAxisY().GetSafeNormal();

	const double EdgePaddingCm = (Profile != nullptr) ? static_cast<double>(Profile->ConnectionCutEdgePaddingCm) : 15.0;
	const double ShearMult = (Profile != nullptr) ? static_cast<double>(Profile->SplitBlockShearMultiplier) : 1.0;
	const double EffectiveShearSpeed = static_cast<double>(WorldSlash.ShearSlideSpeed) * ShearMult;
	const double EffectiveSeparationSpeed = static_cast<double>(WorldSlash.SeparationSpeed);
	const double EffectiveTumbleSpeed = (Profile != nullptr) ? static_cast<double>(Profile->SplitBlockTumbleSpeedRad) : 0.2;
	const FChaosDynamicClusterPhysicsLimits PhysicsLimits = FChaosDynamicClusterPhysicsLimits::FromProfile(Profile);
	const Chaos::FReal SeamSlideAssistDuration = static_cast<Chaos::FReal>((Profile != nullptr) ? Profile->SeamSlideAssistDuration : 0.85f);
	const Chaos::FReal SeamSupportNormalMinDot = static_cast<Chaos::FReal>((Profile != nullptr) ? Profile->SeamSupportNormalMinDot : 0.25f);
	const float DefaultScarWidthCm = (Profile != nullptr) ? Profile->DefaultScarWidthCm : 46.0f;

	TWeakObjectPtr<UChaosSlashDestructionSubsystem> WeakSubsystem(this);
	TSharedPtr<TQueue<FPendingCutGameThreadResult, EQueueMode::Mpsc>, ESPMode::ThreadSafe> SharedResultQueue = PendingCutResults;

	for (TPair<UGeometryCollectionComponent*, TArray<FChaosSlashDirectHit>>& Entry : TargetComponentHits)
	{
		UGeometryCollectionComponent* GCComp = Entry.Key;
		FGeometryCollectionPhysicsProxy* Proxy = IsValid(GCComp) ? GCComp->GetPhysicsProxy() : nullptr;
		if (Proxy == nullptr)
		{
			continue;
		}

		Chaos::FPBDRigidsSolver* Solver = Proxy->GetSolver<Chaos::FPBDRigidsSolver>();
		if (Solver == nullptr)
		{
			continue;
		}

		TWeakObjectPtr<AChaosDestructibleActor> WeakDestructibleActor(Cast<AChaosDestructibleActor>(GCComp->GetOwner()));
		TWeakObjectPtr<UGeometryCollectionComponent> WeakGCComp(GCComp);

		// 预先在 GameThread 聚合该目标的入射面斩痕参数，若物理线程未产生新连通岛则直接复用
		bool bHasSurfaceScar = false;
		FVector ScarLocation = FVector::ZeroVector;
		FVector ScarNormal = -CutForward;
		FVector ScarAxis = SlashLateralAxis;
		float ScarLengthCm = FMath::Clamp(WorldSlash.HalfWidthCm * 2.0f, 140.0f, 2000.0f);

		const TArray<FChaosSlashDirectHit>& CompHits = Entry.Value;
		if (!CompHits.IsEmpty())
		{
			FVector AvgPoint = FVector::ZeroVector;
			FVector AvgNormal = FVector::ZeroVector;
			double MinLateral = TNumericLimits<double>::Max();
			double MaxLateral = TNumericLimits<double>::Lowest();

			for (const FChaosSlashDirectHit& Hit : CompHits)
			{
				AvgPoint += Hit.ImpactPoint;
				if (!Hit.ImpactNormal.IsNearlyZero())
				{
					AvgNormal += Hit.ImpactNormal.GetSafeNormal();
				}
				const double LateralProj = FVector::DotProduct(Hit.ImpactPoint - PlaneOrigin, SlashLateralAxis);
				MinLateral = FMath::Min(MinLateral, LateralProj);
				MaxLateral = FMath::Max(MaxLateral, LateralProj);
			}

			ScarLocation = AvgPoint / static_cast<double>(CompHits.Num());
			ScarNormal = AvgNormal.IsNearlyZero() ? (-CutForward) : AvgNormal.GetSafeNormal();
			ScarAxis = FVector::CrossProduct(PlaneNormal, ScarNormal).GetSafeNormal();
			if (ScarAxis.IsNearlyZero())
			{
				ScarAxis = SlashLateralAxis;
			}
			const double SpanLength = FMath::Max(MaxLateral - MinLateral, 120.0);
			ScarLengthCm = static_cast<float>(FMath::Clamp(SpanLength + 100.0, 140.0, static_cast<double>(WorldSlash.HalfWidthCm) * 2.0));
			bHasSurfaceScar = true;
		}

		const TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> SlideRegistry = EnsureSlideContactModifier(Solver);
		const TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> TimeDilationReg = EnsureDebrisTimeDilationCallback(Solver);
		const double CutServerTime = GetAuthoritativeServerWorldTime();
		EPhysicalSurface SurfaceType = SurfaceType_Default;
		if (const UGeometryCollection* RestCollection = GCComp->GetRestCollection())
		{
			if (const UPhysicalMaterial* PhysMat = RestCollection->PhysicsMaterial.Get())
			{
				SurfaceType = UPhysicalMaterial::DetermineSurfaceType(PhysMat);
			}
		}
		const float HalfWidthCm = static_cast<float>(BoxHalfExtents.Y);
		const float HalfDepthCm = static_cast<float>(BoxHalfExtents.X);

		Solver->EnqueueCommandImmediate([Proxy, Solver, SlideRegistry, TimeDilationReg, CutServerTime, WeakSubsystem, SharedResultQueue, WeakDestructibleActor, WeakGCComp,
			SlashInvTM, BoxHalfExtents, SlashLocalBox, EdgePaddingCm,
			PlaneOrigin, PlaneNormal, CutForward, HalfWidthCm, HalfDepthCm, SurfaceType,
			EffectiveShearSpeed, EffectiveSeparationSpeed, EffectiveTumbleSpeed,
			PhysicsLimits, SeamSlideAssistDuration, SeamSupportNormalMinDot,
			bHasSurfaceScar, ScarLocation, ScarNormal, ScarAxis, ScarLengthCm, DefaultScarWidthCm]()
		{
			Chaos::FPBDRigidsEvolution* Evolution = Solver->GetEvolution();
			if (Evolution == nullptr)
			{
				return;
			}

			TArray<uint32> SeveredEdgePairs;
			TArray<int32> DetachedTransformIndices;
			TArray<TArray<int32>> DetachedClusterLeafGroups;
			TArray<FVector> SeamCrossPoints;
			bool bDidSplitAnyCluster = false;

			ExecuteConnectionCutOnProxy_Internal(
				Proxy,
				Evolution,
				PlaneOrigin,
				PlaneNormal,
				CutForward,
				EffectiveShearSpeed,
				EffectiveSeparationSpeed,
				EffectiveTumbleSpeed,
				PhysicsLimits,
				SlideRegistry,
				TimeDilationReg,
				Solver->GetSolverTime(),
				CutServerTime,
				SeamSlideAssistDuration,
				SeamSupportNormalMinDot,
				[Proxy, &SlashInvTM, &BoxHalfExtents, EdgePaddingCm, PlaneOrigin, PlaneNormal](
					Chaos::FPBDRigidClusteredParticleHandle* ClusterParent,
					const TArray<Chaos::FPBDRigidParticleHandle*>& Children,
					Chaos::FRigidClustering& RigidClustering,
					TArray<uint32>& OutClusterSevered,
					TArray<FVector>& InOutSeamCrossPoints) -> int32
				{
					const Chaos::FRigidTransform3 ParentWorldTM(ClusterParent->GetP(), ClusterParent->GetQ());

					TArray<Chaos::FPBDRigidClusteredParticleHandle*> LocalNodes;
					LocalNodes.Reserve(Children.Num());
					TMap<const Chaos::FPBDRigidParticleHandle*, int32> HandleToLocalIdx;
					HandleToLocalIdx.Reserve(Children.Num());
					TArray<FVector> NodeWorldPositions;
					NodeWorldPositions.Reserve(Children.Num());
					TBitArray<> AnchoredNodes;
					AnchoredNodes.Reserve(Children.Num());

					for (Chaos::FPBDRigidParticleHandle* Child : Children)
					{
						if (Chaos::FPBDRigidClusteredParticleHandle* Clustered = Child ? Child->CastToClustered() : nullptr)
						{
							const int32 LocalIdx = LocalNodes.Num();
							LocalNodes.Add(Clustered);
							HandleToLocalIdx.Add(Clustered, LocalIdx);
							const Chaos::FRigidTransform3 ChildWorldTM = Clustered->ChildToParent() * ParentWorldTM;
							NodeWorldPositions.Add(FVector(ChildWorldTM.GetTranslation()));
							AnchoredNodes.Add(Clustered->IsAnchored() || Clustered->IsKinematic());
						}
					}

					const int32 NumNodes = LocalNodes.Num();
					if (NumNodes <= 1)
					{
						return 0;
					}

					// 收集集群当前全部无向边及跨过有界切面的单面候选断边
					TArray<TPair<int32, int32>> AllEdges;
					TSet<uint32> SeenEdges;
					TSet<uint32> CandidateCutEdges;

					for (int32 LocalA = 0; LocalA < NumNodes; ++LocalA)
					{
						const Chaos::FPBDRigidClusteredParticleHandle* ClusteredA = LocalNodes[LocalA];
						const bool bAnchoredA = AnchoredNodes[LocalA];

						for (const Chaos::TConnectivityEdge<Chaos::FReal>& Edge : ClusteredA->ConnectivityEdges())
						{
							const Chaos::FPBDRigidClusteredParticleHandle* Sibling = Edge.Sibling ? Edge.Sibling->CastToClustered() : nullptr;
							if (Sibling == nullptr || Sibling->Parent() != ClusterParent)
							{
								continue;
							}

							const int32* LocalBPtr = HandleToLocalIdx.Find(Sibling);
							if (LocalBPtr == nullptr || *LocalBPtr == LocalA)
							{
								continue;
							}

							const int32 LocalB = *LocalBPtr;
							const uint32 LocalPacked = FChaosConnectionCutRecord::PackEdgePair(LocalA, LocalB);
							bool bAlreadySeen = false;
							SeenEdges.Add(LocalPacked, &bAlreadySeen);
							if (bAlreadySeen)
							{
								continue;
							}

							AllEdges.Emplace(LocalA, LocalB);

							// 锚定外框/地基内部彼此连接不切断，保证基底结构稳固
							if (bAnchoredA && AnchoredNodes[LocalB])
							{
								continue;
							}

							if (DoesConnectionCrossBoundedSlash(
								SlashInvTM,
								BoxHalfExtents,
								EdgePaddingCm,
								NodeWorldPositions[LocalA],
								NodeWorldPositions[LocalB]))
							{
								CandidateCutEdges.Add(LocalPacked);
							}
						}
					}

					if (CandidateCutEdges.IsEmpty())
					{
						return 0;
					}

					// 归并 3D Voronoi 切面上无同侧邻居的孤立 1 块边界凸粒，确保一刀干净裂为完整大块
					TSet<uint32> FinalCutEdges;
					FilterIsolatedBoundarySlivers(NumNodes, AllEdges, AnchoredNodes, CandidateCutEdges, FinalCutEdges);
					if (FinalCutEdges.IsEmpty())
					{
						return 0;
					}

					// 仅切断最终单面边集，同步采集每条断边与切面的精确交点以定位实体切缝碎屑
					int32 SeveredCount = 0;
					TSet<uint32> RecordedTransformEdges;
					RecordedTransformEdges.Reserve(FinalCutEdges.Num());
					const FVector SafeSeamNormal = PlaneNormal.IsNearlyZero() ? FVector::UpVector : PlaneNormal.GetSafeNormal();

					for (int32 LocalA = 0; LocalA < NumNodes; ++LocalA)
					{
						Chaos::FPBDRigidClusteredParticleHandle* ClusteredA = LocalNodes[LocalA];
						const int32 IdxA = Proxy->GetTransformGroupIndexFromHandle(ClusteredA);

						RigidClustering.RemoveFilteredNodeConnections(ClusteredA, [&](const Chaos::TConnectivityEdge<Chaos::FReal>& Edge) -> bool
						{
							const Chaos::FPBDRigidClusteredParticleHandle* Sibling = Edge.Sibling ? Edge.Sibling->CastToClustered() : nullptr;
							if (Sibling == nullptr || Sibling->Parent() != ClusterParent)
							{
								return false;
							}

							const int32* LocalBPtr = HandleToLocalIdx.Find(Sibling);
							if (LocalBPtr == nullptr)
							{
								return false;
							}

							const uint32 LocalPacked = FChaosConnectionCutRecord::PackEdgePair(LocalA, *LocalBPtr);
							if (!FinalCutEdges.Contains(LocalPacked))
							{
								return false;
							}

							const int32 IdxB = Proxy->GetTransformGroupIndexFromHandle(Sibling);
							if (IdxA != INDEX_NONE && IdxB != INDEX_NONE)
							{
								const uint32 TransformPacked = FChaosConnectionCutRecord::PackEdgePair(IdxA, IdxB);
								bool bAlreadyRecorded = false;
								RecordedTransformEdges.Add(TransformPacked, &bAlreadyRecorded);
								if (!bAlreadyRecorded)
								{
									OutClusterSevered.Add(TransformPacked);
									InOutSeamCrossPoints.Add(ComputeEdgePlaneCrossingWorld(
										NodeWorldPositions[LocalA],
										NodeWorldPositions[*LocalBPtr],
										PlaneOrigin,
										SafeSeamNormal));
								}
							}

							++SeveredCount;
							return true;
						});
					}

					return SeveredCount;
				},
				SeveredEdgePairs,
				DetachedTransformIndices,
				DetachedClusterLeafGroups,
				SeamCrossPoints,
				bDidSplitAnyCluster);

			// 对已处于游离态的单块动态碎屑（且质心落入切口盒内）施加限速轻推与物理护栏，不影响完整集群
			const TArray<Chaos::FPBDRigidClusteredParticleHandle*> AllParticles = Proxy->GetUnorderedParticles_Internal();
			for (Chaos::FPBDRigidClusteredParticleHandle* Particle : AllParticles)
			{
				if (Particle == nullptr || Particle->Disabled() || Particle->Parent() != nullptr || Particle->ClusterIds().NumChildren > 0 || !Particle->IsDynamic())
				{
					continue;
				}
				const FVector WorldPos(Particle->GetX());
				if (SlashLocalBox.IsInside(SlashInvTM.TransformPosition(WorldPos)))
				{
					ApplyDynamicClusterPhysicsLimits_Internal(Particle, PhysicsLimits);
					if (PhysicsLimits.bDetachedDebrisStaticSurfaceOnly)
					{
						ApplyStaticSurfaceOnlyFilterToParticle_Internal(Particle, Evolution->GetRigidClustering().GetChildrenMap(), Evolution);
					}
					else if (SlideRegistry.IsValid() && Particle->UniqueIdx().IsValid())
					{
						SlideRegistry->RegisterTrackedDynamicParticle_Internal(Particle->UniqueIdx().Idx);
					}
					const double SideSign = (FVector::DotProduct(WorldPos - PlaneOrigin, PlaneNormal) >= 0.0) ? 1.0 : -1.0;
					const FVector DeltaVel = CutForward * EffectiveShearSpeed + PlaneNormal * (SideSign * EffectiveSeparationSpeed);
					const double MaxSpeed = static_cast<double>(PhysicsLimits.MaxLinearSpeed);
					if (TimeDilationReg.IsValid() && Particle->UniqueIdx().IsValid())
					{
						TimeDilationReg->ApplyImpulseToParticle_Internal(
							Particle->UniqueIdx().Idx,
							DeltaVel,
							MaxSpeed,
							CutServerTime);
					}
					FVector NewVel = FVector(Particle->GetV()) + DeltaVel;
					if (NewVel.SizeSquared() > FMath::Square(MaxSpeed))
					{
						NewVel = NewVel.GetSafeNormal() * MaxSpeed;
					}
					Particle->SetV(NewVel);
					if (Particle->IsSleeping())
					{
						Evolution->WakeParticle(Particle);
					}
				}
			}

			if ((!SeveredEdgePairs.IsEmpty() || !DetachedTransformIndices.IsEmpty() || (!bDidSplitAnyCluster && bHasSurfaceScar)) && SharedResultQueue.IsValid())
			{
				FPendingCutGameThreadResult CutResult;
				CutResult.TargetActor = WeakDestructibleActor;
				CutResult.TargetGCComp = WeakGCComp;
				CutResult.SeveredEdgePairs = MoveTemp(SeveredEdgePairs);
				CutResult.DetachedTransformIndices = MoveTemp(DetachedTransformIndices);
				CutResult.DetachedDynamicClusters.Reserve(DetachedClusterLeafGroups.Num());
				for (TArray<int32>& LeafGroup : DetachedClusterLeafGroups)
				{
					FDetachedDynamicClusterInfo& ClusterInfo = CutResult.DetachedDynamicClusters.AddDefaulted_GetRef();
					ClusterInfo.LeafTransformIndices = MoveTemp(LeafGroup);
				}
				CutResult.PlaneOrigin = PlaneOrigin;
				CutResult.PlaneNormal = PlaneNormal;
				CutResult.CutForward = CutForward;
				CutResult.HalfWidthCm = HalfWidthCm;
				CutResult.HalfDepthCm = HalfDepthCm;
				CutResult.bHasPreciseSeamBounds = ComputeSeveredSeamBounds(
					PlaneOrigin,
					PlaneNormal,
					CutForward,
					SeamCrossPoints,
					HalfWidthCm,
					HalfDepthCm,
					CutResult.SeamCenter,
					CutResult.HalfWidthCm,
					CutResult.HalfDepthCm);
				CutResult.ShearSlideSpeed = static_cast<float>(EffectiveShearSpeed);
				CutResult.SeparationSpeed = static_cast<float>(EffectiveSeparationSpeed);
				CutResult.TumbleSpeedRad = static_cast<float>(EffectiveTumbleSpeed);
				CutResult.SurfaceType = SurfaceType;
				CutResult.bFromReplicatedReplay = false;
				CutResult.bDidSplitAnyCluster = bDidSplitAnyCluster;
				CutResult.bHasSurfaceScar = bHasSurfaceScar;
				CutResult.ScarLocation = ScarLocation;
				CutResult.ScarNormal = ScarNormal;
				CutResult.ScarAxis = ScarAxis;
				CutResult.ScarLengthCm = ScarLengthCm;
				CutResult.ScarWidthCm = DefaultScarWidthCm;

				SharedResultQueue->Enqueue(MoveTemp(CutResult));

				AsyncTask(ENamedThreads::GameThread, [WeakSubsystem]()
				{
					if (UChaosSlashDestructionSubsystem* GTSubsystem = WeakSubsystem.Get())
					{
						GTSubsystem->FlushPendingCutResults();
					}
				});
			}
		});
	}
}

const UChaosDestructionProfile* UChaosSlashDestructionSubsystem::ResolveEffectiveProfile(const UChaosDestructionProfile* ProfileOverride) const
{
	if (ProfileOverride != nullptr)
	{
		return ProfileOverride;
	}

	if (const ASlashScarManager* ScarManager = ASlashScarManager::FindInWorld(GetWorld()))
	{
		return ScarManager->GetEffectiveProfile();
	}

	return GetDefault<UChaosDestructionProfile>();
}

void UChaosSlashDestructionSubsystem::ReleaseSkyscraperUpperAnchorsIfAuthorized(
	const FWorldBoundedSlash& WorldSlash,
	const TArray<AActor*>& HitActors)
{
	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	TSet<FName> TargetBuildingIds;
	for (AActor* Actor : HitActors)
	{
		if (const AChaosDestructibleActor* Destructible = Cast<AChaosDestructibleActor>(Actor))
		{
			const FName BuildingId = Destructible->GetSkyscraperBuildingId();
			if (!BuildingId.IsNone())
			{
				TargetBuildingIds.Add(BuildingId);
			}
		}
	}

	if (TargetBuildingIds.IsEmpty())
	{
		return;
	}

	const double CutThresholdZ = WorldSlash.CutOrigin.Z - 150.0;
	int32 ReleasedCount = 0;

	for (TActorIterator<AChaosDestructibleActor> It(World); It; ++It)
	{
		AChaosDestructibleActor* Candidate = *It;
		if (!IsValid(Candidate) || !TargetBuildingIds.Contains(Candidate->GetSkyscraperBuildingId()))
		{
			continue;
		}

		// 保留扎根地基的 1-2F 底座，仅解锁切口高度及以上的楼层与屋顶锚定
		if (Candidate->AnchorMode == EChaosDestructibleAnchorMode::BottomBase)
		{
			continue;
		}

		FVector BoundsOrigin = FVector::ZeroVector;
		FVector BoundsExtent = FVector::ZeroVector;
		Candidate->GetActorBounds(/*bOnlyCollidingComponents=*/false, BoundsOrigin, BoundsExtent);
		if ((BoundsOrigin.Z + BoundsExtent.Z) >= CutThresholdZ)
		{
			Candidate->ReleaseAllStructuralAnchors();
			++ReleasedCount;
		}
	}

	UE_LOGF(LogChaosSlashDestruction, Log,
		"Special collapse slash released anchors on %d skyscraper sections above Z=%.0f.",
		ReleasedCount, CutThresholdZ);
}
