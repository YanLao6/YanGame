#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

#include "Async/Async.h"
#include "Chaos/ContactModification.h"
#include "Chaos/PBDRigidClustering.h"
#include "Chaos/PBDRigidClusteringAlgo.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/SimCallbackObject.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Field/FieldSystem.h"
#include "Field/FieldSystemNodes.h"
#include "Field/FieldSystemTypes.h"
#include "GameFramework/PlayerController.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "PBDRigidsSolver.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsField/PhysicsFieldComponent.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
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

/** 记录刚由同一斩击切开的兄弟集群对及其切面滑离辅助窗口参数（仅在物理线程读写）。 */
struct FChaosSlashSlidePairEntry
{
	int32 LowUniqueIdx = INDEX_NONE;
	int32 HighUniqueIdx = INDEX_NONE;
	Chaos::FVec3 NormalLowToHigh = Chaos::FVec3(0.0, 0.0, 1.0);
	Chaos::FReal StartSimTime = static_cast<Chaos::FReal>(0.0);
	Chaos::FReal ExpireSimTime = static_cast<Chaos::FReal>(0.0);
	Chaos::FReal SupportNormalMinDot = static_cast<Chaos::FReal>(0.25);
};

/** 物理线程共享切面滑离注册表：以 Chaos::FUniqueIdx 无序对建索引，避免持有原始粒子指针悬空。 */
struct FChaosSlashSlidePairRegistry
{
	// 过期后额外保留一段时间以兼容物理回滚重模拟窗口
	static constexpr Chaos::FReal RewindRetentionSeconds = static_cast<Chaos::FReal>(2.0);

	TMap<uint64, FChaosSlashSlidePairEntry> ActivePairs;

	static uint64 MakeParticlePairKey(const int32 IdxA, const int32 IdxB)
	{
		const uint32 Low = static_cast<uint32>(FMath::Min(IdxA, IdxB));
		const uint32 High = static_cast<uint32>(FMath::Max(IdxA, IdxB));
		return (static_cast<uint64>(Low) << 32) | static_cast<uint64>(High);
	}

	void RemoveEntriesForParticle_Internal(const int32 UniqueIdx)
	{
		if (UniqueIdx == INDEX_NONE || ActivePairs.IsEmpty())
		{
			return;
		}

		for (auto It = ActivePairs.CreateIterator(); It; ++It)
		{
			if (It.Value().LowUniqueIdx == UniqueIdx || It.Value().HighUniqueIdx == UniqueIdx)
			{
				It.RemoveCurrent();
			}
		}
	}

	void RegisterSplitSiblings_Internal(
		const TArray<Chaos::FPBDRigidClusteredParticleHandle*>& TopLevelSiblings,
		const int32 DisabledParentUniqueIdx,
		const FVector& PlaneOrigin,
		const FVector& SafeNormal,
		const Chaos::FReal CurrentSimTime,
		const Chaos::FReal AssistDuration,
		const Chaos::FReal SupportNormalMinDot)
	{
		RemoveEntriesForParticle_Internal(DisabledParentUniqueIdx);

		if (AssistDuration <= static_cast<Chaos::FReal>(0.0) || TopLevelSiblings.Num() < 2)
		{
			return;
		}

		const Chaos::FReal ClampedMinDot = FMath::Clamp(SupportNormalMinDot, static_cast<Chaos::FReal>(0.0), static_cast<Chaos::FReal>(0.95));
		const Chaos::FReal ExpireTime = CurrentSimTime + AssistDuration;

		for (int32 IndexA = 0; IndexA < TopLevelSiblings.Num(); ++IndexA)
		{
			const Chaos::FPBDRigidClusteredParticleHandle* HandleA = TopLevelSiblings[IndexA];
			if (HandleA == nullptr || !HandleA->UniqueIdx().IsValid())
			{
				continue;
			}
			const bool bDynamicA = HandleA->IsDynamic();
			const int32 UniqueIdxA = HandleA->UniqueIdx().Idx;
			const FVector PosA(HandleA->GetX());
			const double SideA = FVector::DotProduct(PosA - PlaneOrigin, SafeNormal);

			for (int32 IndexB = IndexA + 1; IndexB < TopLevelSiblings.Num(); ++IndexB)
			{
				const Chaos::FPBDRigidClusteredParticleHandle* HandleB = TopLevelSiblings[IndexB];
				if (HandleB == nullptr || !HandleB->UniqueIdx().IsValid())
				{
					continue;
				}
				if (!bDynamicA && !HandleB->IsDynamic())
				{
					continue;
				}

				const int32 UniqueIdxB = HandleB->UniqueIdx().Idx;
				if (UniqueIdxA == UniqueIdxB)
				{
					continue;
				}

				const FVector PosB(HandleB->GetX());
				const double SideB = FVector::DotProduct(PosB - PlaneOrigin, SafeNormal);
				const FVector NormalAtoB = (SideB >= SideA) ? SafeNormal : -SafeNormal;

				FChaosSlashSlidePairEntry Entry;
				Entry.LowUniqueIdx = FMath::Min(UniqueIdxA, UniqueIdxB);
				Entry.HighUniqueIdx = FMath::Max(UniqueIdxA, UniqueIdxB);
				Entry.NormalLowToHigh = Chaos::FVec3((UniqueIdxA < UniqueIdxB) ? NormalAtoB : -NormalAtoB);
				Entry.StartSimTime = CurrentSimTime;
				Entry.ExpireSimTime = ExpireTime;
				Entry.SupportNormalMinDot = ClampedMinDot;

				ActivePairs.Add(MakeParticlePairKey(UniqueIdxA, UniqueIdxB), Entry);
			}
		}
	}

	void PruneExpired_Internal(const Chaos::FReal CurrentSimTime)
	{
		if (ActivePairs.IsEmpty())
		{
			return;
		}

		for (auto It = ActivePairs.CreateIterator(); It; ++It)
		{
			if (CurrentSimTime > (It.Value().ExpireSimTime + RewindRetentionSeconds))
			{
				It.RemoveCurrent();
			}
		}
	}
};

/**
 * 宿傩单面断连专用的 Chaos 物理线程接触修改回调。
 *
 * 在刚分裂出的兄弟集群对的短暂滑离窗口期内：
 * - 禁用侧向/倒钩 Voronoi 凸齿接触点，消除 3D Voronoi 零间隙单面切割导致的燕尾榫互锁；
 * - 将承托接触点法线对齐至数学切面法线、关闭摩擦并钳制齿面穿插弹力，确保横斩不穿模下沉且沿刀面丝滑滑出。
 */
class FChaosSlashSlideContactModifier final
	: public Chaos::TSimCallbackObject<
		Chaos::FSimCallbackNoInput,
		Chaos::FSimCallbackNoOutput,
		Chaos::ESimCallbackOptions::ContactModification>
{
public:
	explicit FChaosSlashSlideContactModifier(TSharedRef<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> InRegistry)
		: Registry(MoveTemp(InRegistry))
	{
	}

private:
	//~Begin ISimCallbackObject Interface
	virtual void OnContactModification_Internal(Chaos::FCollisionContactModifier& Modifier) override
	{
		if (Registry->ActivePairs.IsEmpty())
		{
			return;
		}

		const Chaos::FPhysicsSolverBase* OwnerSolver = GetSolver();
		const Chaos::FReal SimTime = (OwnerSolver != nullptr) ? OwnerSolver->GetSolverTime() : GetSimTime_Internal();
		Registry->PruneExpired_Internal(SimTime);
		if (Registry->ActivePairs.IsEmpty())
		{
			return;
		}

		const Chaos::FReal RawDt = (OwnerSolver != nullptr) ? OwnerSolver->GetLastDt() : GetDeltaTime_Internal();
		const Chaos::FReal Dt = FMath::Max(RawDt, static_cast<Chaos::FReal>(UE_SMALL_NUMBER));
		const Chaos::FReal MaxStepCorrection = FMath::Max(
			static_cast<Chaos::FReal>(0.35),
			static_cast<Chaos::FReal>(1.25 * 980.0) * Dt * Dt);

		for (Chaos::FContactPairModifier& Pair : Modifier)
		{
			const Chaos::TVec2<Chaos::FGeometryParticleHandle*> Particles = Pair.GetParticlePair();
			if (Particles[0] == nullptr || Particles[1] == nullptr)
			{
				continue;
			}

			const Chaos::FUniqueIdx UniqueIdx0 = Particles[0]->UniqueIdx();
			const Chaos::FUniqueIdx UniqueIdx1 = Particles[1]->UniqueIdx();
			if (!UniqueIdx0.IsValid() || !UniqueIdx1.IsValid())
			{
				continue;
			}

			const FChaosSlashSlidePairEntry* Entry = Registry->ActivePairs.Find(
				FChaosSlashSlidePairRegistry::MakeParticlePairKey(UniqueIdx0.Idx, UniqueIdx1.Idx));
			if (Entry == nullptr)
			{
				continue;
			}

			if (SimTime < (Entry->StartSimTime - static_cast<Chaos::FReal>(UE_SMALL_NUMBER)) || SimTime > Entry->ExpireSimTime)
			{
				continue;
			}

			// Chaos 约束法线始终由 Particles[1] 指向 Particles[0]
			const Chaos::FVec3 DesiredNormal = (UniqueIdx0.Idx == Entry->HighUniqueIdx)
				? Entry->NormalLowToHigh
				: -Entry->NormalLowToHigh;

			Pair.ModifyStaticFriction(static_cast<Chaos::FReal>(0.0));
			Pair.ModifyDynamicFriction(static_cast<Chaos::FReal>(0.0));
			Pair.ModifyRestitution(static_cast<Chaos::FReal>(0.0));

			const int32 NumContacts = Pair.GetNumContacts();
			int32 ActiveSupportContacts = 0;

			for (int32 ContactIdx = 0; ContactIdx < NumContacts; ++ContactIdx)
			{
				if (Pair.IsContactPointDisabled(ContactIdx))
				{
					continue;
				}

				const Chaos::FVec3 RawNormal = Pair.GetWorldNormal(ContactIdx);
				const Chaos::FReal AlignDot = Chaos::FVec3::DotProduct(RawNormal, DesiredNormal);
				if (AlignDot < Entry->SupportNormalMinDot)
				{
					Pair.SetContactPointDisabled(ContactIdx);
					continue;
				}

				Pair.ModifyWorldNormal(DesiredNormal, ContactIdx);
				Pair.ModifyEnableFriction(false, ContactIdx);

				const Chaos::FReal RecomputedPhi = Pair.GetSeparation(ContactIdx);
				if (RecomputedPhi < static_cast<Chaos::FReal>(0.0))
				{
					const Chaos::FReal ClampedTargetPhi = FMath::Min(
						static_cast<Chaos::FReal>(0.0),
						RecomputedPhi + MaxStepCorrection);
					Pair.ModifyTargetSeparation(ClampedTargetPhi, ContactIdx);
				}

				++ActiveSupportContacts;
			}

			if (ActiveSupportContacts == 0)
			{
				Pair.Disable();
			}
		}
	}
	//~End ISimCallbackObject Interface

	TSharedRef<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> Registry;
};

namespace
{
	// 定向盒按 100 cm 单位立方体换算 Scale
	constexpr double BoxFalloffUnitSizeCm = 100.0;
	// 刀面向入射反方向回缩余量，确保紧贴外立面的边交点稳定落入有界刀面
	constexpr double EntryBackPaddingCm = 28.0;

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
		const TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe>& SlidePairRegistry,
		const Chaos::FReal CurrentSimTime,
		const Chaos::FReal SeamSlideAssistDuration,
		const Chaos::FReal SeamSupportNormalMinDot,
		TSeverEdgesInClusterFn&& SeverEdgesInClusterFn,
		TArray<uint32>& OutSeveredEdgePairs,
		TArray<int32>& OutDetachedTransformIndices,
		bool& bOutDidSplitAnyCluster)
	{
		OutSeveredEdgePairs.Reset();
		OutDetachedTransformIndices.Reset();
		bOutDidSplitAnyCluster = false;

		if (Proxy == nullptr || Evolution == nullptr)
		{
			return;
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
			const int32 SeveredCount = SeverEdgesInClusterFn(ClusterParent, *ChildrenPtr, RigidClustering, ClusterSeveredPairs);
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
					if (Clustered->IsSleeping())
					{
						Evolution->WakeParticle(Clustered);
					}

					const FVector ClusterWorldPos(Clustered->GetX());
					const double SideSign = (FVector::DotProduct(ClusterWorldPos - PlaneOrigin, SafeNormal) >= 0.0) ? 1.0 : -1.0;
					const FVector SlideVelocity = SafeForward * ShearSlideSpeed + SafeNormal * (SideSign * SeparationSpeed);
					const FVector TumbleAngularVel = TumbleAxis * (SideSign * TumbleSpeedRad);

					Clustered->SetV(Clustered->GetV() + SlideVelocity);
					Clustered->SetW(Clustered->GetW() + TumbleAngularVel);

					CollectDetachedLeafTransformIndices_Internal(
						Proxy,
						Clustered,
						ChildrenMap,
						SeenDetachedIndices,
						OutDetachedTransformIndices);
				}
			}

			RigidClustering.DisableCluster(ClusterParent);

			if (SlidePairRegistry.IsValid())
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
}

void UChaosSlashDestructionSubsystem::Deinitialize()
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
	SlideContactModifier = nullptr;
	RegisteredSlideSolver = nullptr;
	SlidePairRegistry.Reset();

	for (TPair<TWeakObjectPtr<UNiagaraSystem>, TWeakObjectPtr<UNiagaraComponent>>& PoolEntry : PooledDebrisComponents)
	{
		if (UNiagaraComponent* NiagaraComp = PoolEntry.Value.Get(); IsValid(NiagaraComp))
		{
			NiagaraComp->DeactivateImmediate();
			NiagaraComp->DestroyComponent();
		}
	}
	PooledDebrisComponents.Reset();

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
	const Chaos::FReal SeamSlideAssistDuration = static_cast<Chaos::FReal>((Profile != nullptr) ? Profile->SeamSlideAssistDuration : 0.85f);
	const Chaos::FReal SeamSupportNormalMinDot = static_cast<Chaos::FReal>((Profile != nullptr) ? Profile->SeamSupportNormalMinDot : 0.25f);
	TWeakObjectPtr<UChaosSlashDestructionSubsystem> WeakSubsystem(Subsystem);
	TSharedPtr<TQueue<FPendingCutGameThreadResult, EQueueMode::Mpsc>, ESPMode::ThreadSafe> SharedResultQueue =
		(Subsystem != nullptr) ? Subsystem->PendingCutResults : nullptr;
	TWeakObjectPtr<AChaosDestructibleActor> WeakDestructibleActor(Cast<AChaosDestructibleActor>(GCComp->GetOwner()));

	EPhysicalSurface SurfaceType = SurfaceType_Default;
	if (const UGeometryCollection* RestCollection = GCComp->GetRestCollection())
	{
		if (const UPhysicalMaterial* PhysMat = RestCollection->PhysicsMaterial.Get())
		{
			SurfaceType = UPhysicalMaterial::DetermineSurfaceType(PhysMat);
		}
	}

	Solver->EnqueueCommandImmediate([Proxy, Solver, SlideRegistry, WeakSubsystem, SharedResultQueue, WeakDestructibleActor,
		TargetEdges = MoveTemp(TargetEdges), PlaneOrigin, PlaneNormal, CutForward, ShearSpeed, SeparationSpeed, TumbleSpeed,
		SeamSlideAssistDuration, SeamSupportNormalMinDot, SurfaceType]()
	{
		Chaos::FPBDRigidsEvolution* Evolution = Solver->GetEvolution();
		if (Evolution == nullptr)
		{
			return;
		}

		TArray<uint32> UnusedSevered;
		TArray<int32> DetachedTransformIndices;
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
			SlideRegistry,
			Solver->GetSolverTime(),
			SeamSlideAssistDuration,
			SeamSupportNormalMinDot,
			[Proxy, &TargetEdges](
				Chaos::FPBDRigidClusteredParticleHandle* ClusterParent,
				const TArray<Chaos::FPBDRigidParticleHandle*>& Children,
				Chaos::FRigidClustering& RigidClustering,
				TArray<uint32>& OutClusterSevered) -> int32
			{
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

						OutClusterSevered.Add(Packed);
						++SeveredCount;
						return true;
					});
				}
				return SeveredCount;
			},
			UnusedSevered,
			DetachedTransformIndices,
			bDidSplit);

		if ((!DetachedTransformIndices.IsEmpty() || !UnusedSevered.IsEmpty()) && SharedResultQueue.IsValid())
		{
			FPendingCutGameThreadResult ReplayResult;
			ReplayResult.TargetActor = WeakDestructibleActor;
			ReplayResult.SeveredEdgePairs = MoveTemp(UnusedSevered);
			ReplayResult.DetachedTransformIndices = MoveTemp(DetachedTransformIndices);
			ReplayResult.PlaneOrigin = PlaneOrigin;
			ReplayResult.PlaneNormal = PlaneNormal;
			ReplayResult.CutForward = CutForward;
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

		// 切口实际切断连接边时，在双端本地派发 GPU 二级碎屑与烟尘（零额外网络带宽）
		if (!Result.SeveredEdgePairs.IsEmpty())
		{
			FChaosSecondaryDebrisBurst SeamBurst;
			SeamBurst.Origin = Result.bHasSurfaceScar ? Result.ScarLocation : Result.PlaneOrigin;
			SeamBurst.PlaneNormal = Result.PlaneNormal;
			SeamBurst.ShearForward = Result.CutForward;
			SeamBurst.HalfWidthCm = Result.HalfWidthCm;
			SeamBurst.HalfDepthCm = Result.HalfDepthCm;
			SeamBurst.InheritedVelocity = Result.CutForward * Result.ShearSlideSpeed;
			SeamBurst.BurstCount = 0;
			SeamBurst.DebrisScale = Result.bDidSplitAnyCluster ? 1.0f : 0.65f;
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

bool UChaosSlashDestructionSubsystem::SubmitSecondaryDebrisBurst(
	const FChaosSecondaryDebrisBurst& Burst,
	const UChaosDestructionProfile* ProfileOverride)
{
	const UChaosDestructionProfile* Profile = ResolveEffectiveProfile(ProfileOverride);
	const int32 MaxBurstsPerFrame = (Profile != nullptr) ? FMath::Max(Profile->MaxSecondaryDebrisBurstsPerFrame, 1) : 8;
	const float MaxDistanceCm = (Profile != nullptr) ? Profile->MaxSecondaryDebrisDistanceCm : 12000.0f;

	if (!IsWithinSecondaryDebrisDistance(Burst.Origin, MaxDistanceCm))
	{
		return false;
	}

	if (LastDebrisBurstFrameCounter != GFrameCounter)
	{
		LastDebrisBurstFrameCounter = GFrameCounter;
		DebrisBurstsThisFrame = 0;
	}

	if (DebrisBurstsThisFrame >= MaxBurstsPerFrame)
	{
		return false;
	}

	FChaosSecondaryDebrisBurst ResolvedBurst = Burst;
	ResolvedBurst.PlaneNormal = ResolvedBurst.PlaneNormal.IsNearlyZero() ? FVector::UpVector : ResolvedBurst.PlaneNormal.GetSafeNormal();
	ResolvedBurst.ShearForward = ResolvedBurst.ShearForward.IsNearlyZero() ? FVector::ForwardVector : ResolvedBurst.ShearForward.GetSafeNormal();

	if (ResolvedBurst.BurstCount <= 0)
	{
		const float CountPerMeter = (Profile != nullptr) ? Profile->SeamDebrisCountPerMeter : 16.0f;
		const int32 MinCount = (Profile != nullptr) ? Profile->MinSeamDebrisCount : 12;
		const int32 MaxCount = (Profile != nullptr) ? Profile->MaxSeamDebrisCount : 64;
		const float SeamLengthMeters = FMath::Max((ResolvedBurst.HalfWidthCm * 2.0f) / 100.0f, 0.5f);
		ResolvedBurst.BurstCount = FMath::Clamp(FMath::RoundToInt(SeamLengthMeters * CountPerMeter), MinCount, MaxCount);
	}

	++DebrisBurstsThisFrame;
	++DispatchedSecondaryDebrisBurstCount;
	LastDispatchedSecondaryDebrisBurst = ResolvedBurst;

	UNiagaraSystem* DebrisSystem = (Profile != nullptr) ? Profile->ResolveSecondaryDebrisSystem(ResolvedBurst.SurfaceType) : nullptr;
	if (IsValid(DebrisSystem) && DebrisSystem->IsValid())
	{
		if (UNiagaraComponent* PooledComp = AcquirePooledDebrisComponent(DebrisSystem))
		{
			const FMatrix OrientMat = FRotationMatrix::MakeFromXZ(ResolvedBurst.ShearForward, ResolvedBurst.PlaneNormal);
			PooledComp->SetWorldLocationAndRotation(ResolvedBurst.Origin, FQuat(OrientMat));
			PooledComp->SetVariableVec3(FName(TEXT("User.BurstOrigin")), ResolvedBurst.Origin);
			PooledComp->SetVariableVec3(FName(TEXT("User.BurstNormal")), ResolvedBurst.PlaneNormal);
			PooledComp->SetVariableVec3(FName(TEXT("User.BurstForward")), ResolvedBurst.ShearForward);
			PooledComp->SetVariableVec3(FName(TEXT("User.BurstVelocity")), ResolvedBurst.InheritedVelocity);
			PooledComp->SetVariableFloat(FName(TEXT("User.BurstHalfWidth")), ResolvedBurst.HalfWidthCm);
			PooledComp->SetVariableFloat(FName(TEXT("User.BurstHalfDepth")), ResolvedBurst.HalfDepthCm);
			PooledComp->SetVariableInt(FName(TEXT("User.BurstCount")), ResolvedBurst.BurstCount);
			PooledComp->SetVariableFloat(FName(TEXT("User.DebrisScale")), ResolvedBurst.DebrisScale);
			PooledComp->Activate(/*bReset=*/true);
		}
	}

	UE_LOGF(LogChaosSlashDestruction, Verbose,
		"Dispatched secondary GPU debris burst #%d: Count=%d Surface=%d Origin=(%.0f,%.0f,%.0f) System=%ls",
		DispatchedSecondaryDebrisBurstCount,
		ResolvedBurst.BurstCount,
		static_cast<int32>(ResolvedBurst.SurfaceType.GetValue()),
		ResolvedBurst.Origin.X, ResolvedBurst.Origin.Y, ResolvedBurst.Origin.Z,
		*GetNameSafe(DebrisSystem));

	return true;
}

bool UChaosSlashDestructionSubsystem::SubmitTransientGPUPhysicsField(
	const FTransform& BoxTransform,
	const FVector& LinearVelocityWorld)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->PhysicsField == nullptr)
	{
		return false;
	}

	const double Speed = LinearVelocityWorld.Size();
	if (Speed <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}

	const FVector Direction = LinearVelocityWorld / Speed;
	FBoxFalloff* BoxFalloff = new FBoxFalloff(
		/*MagnitudeIn=*/1.0f,
		/*MinRangeIn=*/0.0f,
		/*MaxRangeIn=*/1.0f,
		/*DefaultIn=*/0.0f,
		BoxTransform,
		EFieldFalloffType::Field_Falloff_Linear);
	FUniformVector* UniformVelocity = new FUniformVector(static_cast<float>(Speed), Direction);
	FCullingField<FVector>* BoundedVelocityField = new FCullingField<FVector>(
		BoxFalloff,
		UniformVelocity,
		EFieldCullingOperationType::Field_Culling_Outside);

	FFieldSystemCommand FieldCommand(GetFieldPhysicsName(EFieldPhysicsType::Field_LinearVelocity), BoundedVelocityField);
	FieldCommand.InitFieldNodes(World->GetTimeSeconds(), FName(TEXT("SukunaSlashGPUField")));

	World->PhysicsField->AddTransientCommand(FieldCommand, /*bIsGPUField=*/true);
	++DispatchedGPUPhysicsFieldCount;

	UE_LOGF(LogChaosSlashDestruction, Verbose,
		"Submitted transient GPU PhysicsField #%d: Speed=%.1f Center=(%.0f,%.0f,%.0f)",
		DispatchedGPUPhysicsFieldCount, Speed,
		BoxTransform.GetLocation().X, BoxTransform.GetLocation().Y, BoxTransform.GetLocation().Z);

	return true;
}

UNiagaraComponent* UChaosSlashDestructionSubsystem::AcquirePooledDebrisComponent(UNiagaraSystem* DebrisSystem)
{
	if (!IsValid(DebrisSystem) || !DebrisSystem->IsValid())
	{
		return nullptr;
	}

	if (const TWeakObjectPtr<UNiagaraComponent>* FoundComp = PooledDebrisComponents.Find(DebrisSystem))
	{
		if (UNiagaraComponent* ExistingComp = FoundComp->Get(); IsValid(ExistingComp))
		{
			return ExistingComp;
		}
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return nullptr;
	}

	AActor* HostActor = DebrisPoolHostActor.Get();
	if (!IsValid(HostActor))
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		HostActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!IsValid(HostActor))
		{
			return nullptr;
		}
		DebrisPoolHostActor = HostActor;
	}

	UNiagaraComponent* NewComp = NewObject<UNiagaraComponent>(HostActor);
	if (NewComp == nullptr)
	{
		return nullptr;
	}

	NewComp->SetAsset(DebrisSystem);
	NewComp->SetAutoActivate(false);
	NewComp->SetAutoDestroy(false);
	NewComp->RegisterComponentWithWorld(World);

	PooledDebrisComponents.Add(DebrisSystem, NewComp);
	return NewComp;
}

bool UChaosSlashDestructionSubsystem::IsWithinSecondaryDebrisDistance(const FVector& WorldLocation, const float MaxDistanceCm) const
{
	const UWorld* World = GetWorld();
	if (World == nullptr || MaxDistanceCm <= 0.0f)
	{
		return true;
	}

	const double MaxDistSq = FMath::Square(static_cast<double>(MaxDistanceCm));
	bool bFoundLocalViewer = false;

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC == nullptr || !PC->IsLocalController())
		{
			continue;
		}

		bFoundLocalViewer = true;
		FVector ViewLocation = FVector::ZeroVector;
		FRotator ViewRotation = FRotator::ZeroRotator;
		PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
		if (FVector::DistSquared(ViewLocation, WorldLocation) <= MaxDistSq)
		{
			return true;
		}
	}

	// 无本地玩家控制器的无头自动化测试或专用服直通路径不因缺少视点误裁剪
	return !bFoundLocalViewer;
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
	const double EffectiveTumbleSpeed = (Profile != nullptr) ? static_cast<double>(Profile->SplitBlockTumbleSpeedRad) : 1.2;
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

		Solver->EnqueueCommandImmediate([Proxy, Solver, SlideRegistry, WeakSubsystem, SharedResultQueue, WeakDestructibleActor,
			SlashInvTM, BoxHalfExtents, SlashLocalBox, EdgePaddingCm,
			PlaneOrigin, PlaneNormal, CutForward, HalfWidthCm, HalfDepthCm, SurfaceType,
			EffectiveShearSpeed, EffectiveSeparationSpeed, EffectiveTumbleSpeed,
			SeamSlideAssistDuration, SeamSupportNormalMinDot,
			bHasSurfaceScar, ScarLocation, ScarNormal, ScarAxis, ScarLengthCm, DefaultScarWidthCm]()
		{
			Chaos::FPBDRigidsEvolution* Evolution = Solver->GetEvolution();
			if (Evolution == nullptr)
			{
				return;
			}

			TArray<uint32> SeveredEdgePairs;
			TArray<int32> DetachedTransformIndices;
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
				SlideRegistry,
				Solver->GetSolverTime(),
				SeamSlideAssistDuration,
				SeamSupportNormalMinDot,
				[Proxy, &SlashInvTM, &BoxHalfExtents, EdgePaddingCm](
					Chaos::FPBDRigidClusteredParticleHandle* ClusterParent,
					const TArray<Chaos::FPBDRigidParticleHandle*>& Children,
					Chaos::FRigidClustering& RigidClustering,
					TArray<uint32>& OutClusterSevered) -> int32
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

					// 仅切断最终单面边集，绝不额外剥离切缝碎块或切断碎块另一侧连接
					int32 SeveredCount = 0;
					TSet<uint32> RecordedTransformEdges;
					RecordedTransformEdges.Reserve(FinalCutEdges.Num());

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
				bDidSplitAnyCluster);

			// 对已处于游离态的单块动态碎屑（且质心落入切口盒内）仅施加轻推，不影响任何完整集群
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
					const double SideSign = (FVector::DotProduct(WorldPos - PlaneOrigin, PlaneNormal) >= 0.0) ? 1.0 : -1.0;
					Particle->SetV(Particle->GetV() + CutForward * EffectiveShearSpeed + PlaneNormal * (SideSign * EffectiveSeparationSpeed));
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
				CutResult.SeveredEdgePairs = MoveTemp(SeveredEdgePairs);
				CutResult.DetachedTransformIndices = MoveTemp(DetachedTransformIndices);
				CutResult.PlaneOrigin = PlaneOrigin;
				CutResult.PlaneNormal = PlaneNormal;
				CutResult.CutForward = CutForward;
				CutResult.HalfWidthCm = HalfWidthCm;
				CutResult.HalfDepthCm = HalfDepthCm;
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
