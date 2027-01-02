#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

#include "Chaos/CollisionFilterData.h"
#include "Chaos/PBDRigidClustering.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Field/FieldSystem.h"
#include "Field/FieldSystemNodes.h"
#include "Field/FieldSystemTypes.h"
#include "GameFramework/PlayerController.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionEngineRemoval.h"
#include "GeometryCollectionProxyData.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "PBDRigidsSolver.h"
#include "PhysicsField/PhysicsFieldComponent.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosDebrisTimeDilationCallback.h"
#include "SukunaSlash/ChaosSlashSlideContactModifier.h"

DEFINE_LOG_CATEGORY_STATIC(LogChaosSlashSecondaryEffects, Log, All);

bool UChaosSlashDestructionSubsystem::SubmitSecondaryDebrisBurst(
	const FChaosSecondaryDebrisBurst& Burst,
	const UChaosDestructionProfile* ProfileOverride)
{
	const UChaosDestructionProfile* Profile = ResolveEffectiveProfile(ProfileOverride);
	const int32 MaxBurstsPerFrame = (Profile != nullptr) ? FMath::Max(Profile->MaxSecondaryDebrisBurstsPerFrame, 1) : 16;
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
		const float CountPerMeter = (Profile != nullptr) ? Profile->SeamDebrisCountPerMeter : 28.0f;
		const int32 MinCount = (Profile != nullptr) ? Profile->MinSeamDebrisCount : 36;
		const int32 MaxCount = (Profile != nullptr) ? Profile->MaxSeamDebrisCount : 110;
		const float SeamSpanMeters = FMath::Max((ResolvedBurst.HalfWidthCm + ResolvedBurst.HalfDepthCm) / 100.0f, 1.0f);
		ResolvedBurst.BurstCount = FMath::Clamp(FMath::RoundToInt(SeamSpanMeters * CountPerMeter), MinCount, MaxCount);
	}

	++DebrisBurstsThisFrame;
	++DispatchedSecondaryDebrisBurstCount;
	LastDispatchedSecondaryDebrisBurst = ResolvedBurst;

	UNiagaraSystem* DebrisSystem = (Profile != nullptr) ? Profile->ResolveSecondaryDebrisSystem(ResolvedBurst.SurfaceType) : nullptr;
	if (IsValid(DebrisSystem))
	{
		const int32 MaxPoolSize = (Profile != nullptr) ? FMath::Max(Profile->SecondaryDebrisPoolSizePerSystem, 1) : 8;
		if (UNiagaraComponent* PooledComp = AcquirePooledDebrisComponent(DebrisSystem, MaxPoolSize))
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
			PooledComp->SetCustomTimeDilation(GetCurrentDebrisTimeScale());
			PooledComp->Activate(/*bReset=*/true);
			LastDispatchedDebrisComponent = PooledComp;
		}
	}

	UE_LOGF(LogChaosSlashSecondaryEffects, Verbose,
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

	UE_LOGF(LogChaosSlashSecondaryEffects, Verbose,
		"Submitted transient GPU PhysicsField #%d: Speed=%.1f Center=(%.0f,%.0f,%.0f)",
		DispatchedGPUPhysicsFieldCount, Speed,
		BoxTransform.GetLocation().X, BoxTransform.GetLocation().Y, BoxTransform.GetLocation().Z);

	return true;
}

uint64 UChaosSlashDestructionSubsystem::GetDetachedDebrisStaticOnlyBlockChannelMask()
{
	return (1ULL << static_cast<uint64>(ECC_WorldStatic))
		| (1ULL << static_cast<uint64>(ECC_Visibility));
}

int32 UChaosSlashDestructionSubsystem::GetPendingSmallClusterRemovalCount() const
{
	int32 Count = 0;
	for (const FPendingSmallClusterRemoval& Entry : PendingSmallClusterRemovals)
	{
		if (Entry.bAutoRemove && !Entry.bRequiresSettledState)
		{
			++Count;
		}
	}
	return Count;
}

int32 UChaosSlashDestructionSubsystem::GetPendingDetachedDebrisRemovalCount() const
{
	int32 Count = 0;
	for (const FPendingSmallClusterRemoval& Entry : PendingSmallClusterRemovals)
	{
		if (Entry.bAutoRemove)
		{
			++Count;
		}
	}
	return Count;
}

bool UChaosSlashDestructionSubsystem::ApplyStaticSurfaceOnlyFilterToGTLeaves(
	UGeometryCollectionComponent* GCComp,
	const TConstArrayView<int32> LeafTransformIndices)
{
	if (!IsValid(GCComp) || LeafTransformIndices.IsEmpty())
	{
		return true;
	}

	FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy();
	if (Proxy == nullptr)
	{
		return false;
	}

	const uint64 AllowedBlockMask = GetDetachedDebrisStaticOnlyBlockChannelMask();
	bool bAllLeavesReady = true;
	bool bVisitedAnyLeaf = false;

	for (const int32 LeafIdx : LeafTransformIndices)
	{
		FGeometryCollectionPhysicsProxy::FParticle* GTParticle = Proxy->GetParticleByIndex_External(LeafIdx);
		if (GTParticle == nullptr)
		{
			bAllLeavesReady = false;
			continue;
		}

		const Chaos::FShapesArray& Shapes = GTParticle->ShapesArray();
		if (Shapes.IsEmpty())
		{
			bAllLeavesReady = false;
			continue;
		}

		bVisitedAnyLeaf = true;
		for (const TUniquePtr<Chaos::FPerShapeData>& Shape : Shapes)
		{
			if (Shape == nullptr)
			{
				continue;
			}

			const Chaos::Filter::FShapeFilterData CurrentFilter = Shape->GetShapeFilterData();
			if (CurrentFilter.GetBlockChannels() != AllowedBlockMask || CurrentFilter.GetOverlapChannels() != 0)
			{
				PRAGMA_DISABLE_INTERNAL_WARNINGS
				const Chaos::Filter::FShapeFilterData StaticOnlyFilter = Chaos::Filter::FShapeFilterBuilder(CurrentFilter)
					.SetBlockChannelMask(AllowedBlockMask)
					.SetOverlapChannelMask(0)
					.Build();
				PRAGMA_ENABLE_INTERNAL_WARNINGS
				Shape->SetShapeFilterData(StaticOnlyFilter);
			}
		}
	}

	return bAllLeavesReady && bVisitedAnyLeaf;
}

void UChaosSlashDestructionSubsystem::RegisterSmallClustersForAutoRemoval(
	UGeometryCollectionComponent* GCComp,
	const TArray<FDetachedDynamicClusterInfo>& DetachedClusters,
	const UChaosDestructionProfile* Profile)
{
	if (!IsValid(GCComp) || DetachedClusters.IsEmpty())
	{
		return;
	}

	const bool bStaticSurfaceOnly = (Profile != nullptr) ? Profile->bDetachedDebrisStaticSurfaceOnly : true;
	const int32 SmallMaxChunks = (Profile != nullptr) ? Profile->SmallClusterAutoRemoveMaxChunks : 10;
	const float SmallDelaySeconds = FMath::Max((Profile != nullptr) ? Profile->SmallClusterAutoRemoveDelaySeconds : 1.5f, 0.0f);
	const float FadeDurationSeconds = FMath::Max((Profile != nullptr) ? Profile->SmallClusterFadeOutDurationSeconds : 0.8f, 0.05f);
	const bool bRemoveSettledLarge = (Profile != nullptr) ? Profile->bAutoRemoveSettledLargeDebris : true;
	const float SettledDelaySeconds = FMath::Max((Profile != nullptr) ? Profile->DetachedDebrisSettledRemoveDelaySeconds : 1.8f, 0.0f);
	const float MaxLifetimeSeconds = FMath::Max((Profile != nullptr) ? Profile->DetachedDebrisMaxLifetimeSeconds : 6.0f, 0.5f);
	const float SettledSpeedThresholdCm = FMath::Max((Profile != nullptr) ? Profile->DetachedDebrisSettledSpeedThresholdCm : 45.0f, 1.0f);

	// 任意已被二次补刀重新切分的叶子先从旧清理队列中剔除，确保归属最新碎块集
	TSet<int32> AllNewDetachedLeaves;
	for (const FDetachedDynamicClusterInfo& ClusterInfo : DetachedClusters)
	{
		for (const int32 LeafIdx : ClusterInfo.LeafTransformIndices)
		{
			AllNewDetachedLeaves.Add(LeafIdx);
		}
	}

	for (int32 ExistingIdx = PendingSmallClusterRemovals.Num() - 1; ExistingIdx >= 0; --ExistingIdx)
	{
		FPendingSmallClusterRemoval& Existing = PendingSmallClusterRemovals[ExistingIdx];
		if (Existing.TargetGCComp.Get() != GCComp)
		{
			continue;
		}

		Existing.LeafTransformIndices.RemoveAll([&AllNewDetachedLeaves](const int32 LeafIdx)
		{
			return AllNewDetachedLeaves.Contains(LeafIdx);
		});

		if (Existing.LeafTransformIndices.IsEmpty())
		{
			PendingSmallClusterRemovals.RemoveAtSwap(ExistingIdx);
		}
	}

	bool bAddedAny = false;
	for (const FDetachedDynamicClusterInfo& ClusterInfo : DetachedClusters)
	{
		const int32 ChunkCount = ClusterInfo.LeafTransformIndices.Num();
		if (ChunkCount <= 0)
		{
			continue;
		}

		const bool bGTFilterAppliedNow = bStaticSurfaceOnly
			? ApplyStaticSurfaceOnlyFilterToGTLeaves(GCComp, ClusterInfo.LeafTransformIndices)
			: true;

		const bool bIsSmallCluster = (SmallMaxChunks > 0) && (ChunkCount <= SmallMaxChunks);
		const bool bShouldAutoRemove = bIsSmallCluster || bRemoveSettledLarge;

		if (!bShouldAutoRemove && (!bStaticSurfaceOnly || bGTFilterAppliedNow))
		{
			continue;
		}

		FPendingSmallClusterRemoval& Entry = PendingSmallClusterRemovals.AddDefaulted_GetRef();
		Entry.TargetGCComp = GCComp;
		Entry.LeafTransformIndices = ClusterInfo.LeafTransformIndices;
		Entry.ElapsedSeconds = 0.0f;
		Entry.SettledElapsedSeconds = 0.0f;
		Entry.FadeElapsedSeconds = 0.0f;
		Entry.DelaySeconds = bIsSmallCluster ? SmallDelaySeconds : SettledDelaySeconds;
		Entry.MaxLifetimeSeconds = MaxLifetimeSeconds;
		Entry.FadeDurationSeconds = FadeDurationSeconds;
		Entry.SettledSpeedThresholdCm = SettledSpeedThresholdCm;
		Entry.MaxAllowedChunks = bIsSmallCluster ? SmallMaxChunks : 0;
		Entry.bRequiresSettledState = !bIsSmallCluster;
		Entry.bAutoRemove = bShouldAutoRemove;
		Entry.bIsFadingOut = false;
		Entry.bPendingGTStaticOnlyFilter = bStaticSurfaceOnly && !bGTFilterAppliedNow;
		bAddedAny = true;
	}

	if (bAddedAny)
	{
		EnsureSmallClusterCleanupTickerActive();
	}
}

void UChaosSlashDestructionSubsystem::TickSmallClusterRemovals(const float DeltaTime)
{
	if (DeltaTime <= 0.0f || PendingSmallClusterRemovals.IsEmpty())
	{
		return;
	}

	constexpr float MinFallGraceSeconds = 0.35f;
	constexpr float PoseSampleIntervalSeconds = 0.15f;
	constexpr double SettledAngularSpeedThresholdRad = 0.75;
	const float DebrisTimeScale = GetCurrentDebrisTimeScale();
	const float EffectiveDeltaTime = DeltaTime * DebrisTimeScale;

	for (int32 EntryIdx = PendingSmallClusterRemovals.Num() - 1; EntryIdx >= 0; --EntryIdx)
	{
		FPendingSmallClusterRemoval& Entry = PendingSmallClusterRemovals[EntryIdx];
		UGeometryCollectionComponent* GCComp = Entry.TargetGCComp.Get();
		if (!IsValid(GCComp) || Entry.LeafTransformIndices.IsEmpty())
		{
			PendingSmallClusterRemovals.RemoveAtSwap(EntryIdx);
			continue;
		}

		if (Entry.bPendingGTStaticOnlyFilter)
		{
			if (ApplyStaticSurfaceOnlyFilterToGTLeaves(GCComp, Entry.LeafTransformIndices))
			{
				Entry.bPendingGTStaticOnlyFilter = false;
			}
		}

		if (!Entry.bAutoRemove)
		{
			if (!Entry.bPendingGTStaticOnlyFilter)
			{
				PendingSmallClusterRemovals.RemoveAtSwap(EntryIdx);
			}
			continue;
		}

		// 时间暂停或极度慢动作期间暂停推进残骸生命周期与落地稳态判定，防止悬空碎块在半空提前淡出消失
		if (EffectiveDeltaTime <= UE_SMALL_NUMBER)
		{
			continue;
		}

		Entry.ElapsedSeconds += EffectiveDeltaTime;

		if (!Entry.bIsFadingOut)
		{
			if (!Entry.bRequiresSettledState)
			{
				if (Entry.ElapsedSeconds >= Entry.DelaySeconds)
				{
					Entry.bIsFadingOut = true;
				}
			}
			else
			{
				// 按固定采样窗（0.15s，覆盖多个固定物理步）差分 GTParticle 位姿，避免高帧率空物理帧误判滞空停稳
				Entry.PoseSampleElapsedSeconds += EffectiveDeltaTime;
				if (!Entry.bHasTrackedPose || Entry.PoseSampleElapsedSeconds >= PoseSampleIntervalSeconds)
				{
					if (FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy())
					{
						for (const int32 LeafIdx : Entry.LeafTransformIndices)
						{
							if (const FGeometryCollectionPhysicsProxy::FParticle* GTParticle = Proxy->GetParticleByIndex_External(LeafIdx))
							{
								const FVector CurrentPos(GTParticle->GetX());
								const FQuat CurrentRot(GTParticle->GetR());
								if (Entry.bHasTrackedPose)
								{
									const double WindowDt = FMath::Max(static_cast<double>(Entry.PoseSampleElapsedSeconds), 1.0e-3);
									const double LinSpeed = FVector::Dist(CurrentPos, Entry.LastTrackedPosition) / WindowDt;
									const double AngSpeed = static_cast<double>(Entry.LastTrackedRotation.AngularDistance(CurrentRot)) / WindowDt;
									Entry.bLastSampleSettled = (LinSpeed <= static_cast<double>(Entry.SettledSpeedThresholdCm))
										&& (AngSpeed <= SettledAngularSpeedThresholdRad);
								}
								Entry.LastTrackedPosition = CurrentPos;
								Entry.LastTrackedRotation = CurrentRot;
								Entry.bHasTrackedPose = true;
								Entry.PoseSampleElapsedSeconds = 0.0f;
								break;
							}
						}
					}
				}

				if (Entry.ElapsedSeconds >= MinFallGraceSeconds && Entry.bLastSampleSettled)
				{
					Entry.SettledElapsedSeconds += EffectiveDeltaTime;
				}
				else
				{
					Entry.SettledElapsedSeconds = 0.0f;
				}

				if (Entry.SettledElapsedSeconds >= Entry.DelaySeconds || Entry.ElapsedSeconds >= Entry.MaxLifetimeSeconds)
				{
					Entry.bIsFadingOut = true;
				}
			}

			if (!Entry.bIsFadingOut)
			{
				continue;
			}
		}

		Entry.FadeElapsedSeconds += EffectiveDeltaTime;
		const float Alpha = FMath::Clamp(Entry.FadeElapsedSeconds / FMath::Max(Entry.FadeDurationSeconds, 0.05f), 0.0f, 1.0f);
		const bool bFinished = (Alpha >= 1.0f);

		if (FGeometryDynamicCollection* DynamicCollection = GCComp->GetDynamicCollection())
		{
			FGeometryCollectionDecayDynamicFacade DecayFacade(*DynamicCollection);
			if (!DecayFacade.IsValid())
			{
				DecayFacade.AddAttributes();
			}

			if (DecayFacade.IsValid())
			{
				const int32 DecaySize = DecayFacade.GetDecayAttributeSize();
				for (const int32 LeafIdx : Entry.LeafTransformIndices)
				{
					if (LeafIdx >= 0 && LeafIdx < DecaySize)
					{
						const float CurrentDecay = DecayFacade.GetDecay(LeafIdx);
						if (Alpha > CurrentDecay)
						{
							DecayFacade.SetDecay(LeafIdx, Alpha);
						}
					}

					if (bFinished && LeafIdx >= 0 && LeafIdx < DynamicCollection->GetNumTransforms())
					{
						FTransform3f ZeroScaleTM = DynamicCollection->GetTransform(LeafIdx);
						ZeroScaleTM.SetScale3D(FVector3f::ZeroVector);
						DynamicCollection->SetTransform(LeafIdx, ZeroScaleTM);
					}
				}
				DynamicCollection->MakeDirty();
			}
		}

		if (bFinished)
		{
			if (FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy())
			{
				for (const int32 LeafIdx : Entry.LeafTransformIndices)
				{
					if (FGeometryCollectionPhysicsProxy::FParticle* GTParticle = Proxy->GetParticleByIndex_External(LeafIdx))
					{
						for (const TUniquePtr<Chaos::FPerShapeData>& Shape : GTParticle->ShapesArray())
						{
							if (Shape != nullptr)
							{
								Shape->SetQueryEnabled(false);
								Shape->SetSimEnabled(false);
							}
						}
					}
				}
			}

			GCComp->MarkRenderDynamicDataDirty();
			TArray<int32> LeavesToDisable = MoveTemp(Entry.LeafTransformIndices);
			const int32 MaxAllowedChunks = Entry.MaxAllowedChunks;
			PendingSmallClusterRemovals.RemoveAtSwap(EntryIdx);
			++AutoRemovedSmallClusterCount;

			DisableRemovedSmallClusterOnPhysicsThread(GCComp, MoveTemp(LeavesToDisable), MaxAllowedChunks);
		}
		else if (FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy())
		{
			// 触发一次物理脏标记同步，使已休眠的残骸也能在 OnPostPhysicsSync 中逐帧平滑缩小
			if (Chaos::FPBDRigidsSolver* Solver = Proxy->GetSolver<Chaos::FPBDRigidsSolver>())
			{
				const int32 RepLeafIdx = Entry.LeafTransformIndices[0];
				Solver->EnqueueCommandImmediate([Proxy, Solver, RepLeafIdx]()
				{
					if (Chaos::FPBDRigidClusteredParticleHandle* Handle = Proxy->GetParticle_Internal(RepLeafIdx))
					{
						while (Handle->Parent() != nullptr)
						{
							Handle = Handle->Parent();
						}
						Solver->GetParticles().MarkTransientDirtyParticle(Handle);
					}
				});
			}
		}
	}

	if (PendingSmallClusterRemovals.IsEmpty())
	{
		StopSmallClusterCleanupTicker();
	}
}

void UChaosSlashDestructionSubsystem::DisableRemovedSmallClusterOnPhysicsThread(
	UGeometryCollectionComponent* GCComp,
	TArray<int32> LeafTransformIndices,
	const int32 MaxAllowedChunks)
{
	if (!IsValid(GCComp) || LeafTransformIndices.IsEmpty())
	{
		return;
	}

	FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy();
	Chaos::FPBDRigidsSolver* Solver = (Proxy != nullptr) ? Proxy->GetSolver<Chaos::FPBDRigidsSolver>() : nullptr;
	if (Proxy == nullptr || Solver == nullptr)
	{
		return;
	}

	const TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> SlideRegistry = SlidePairRegistry;
	const TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> TimeDilationReg = DebrisTimeDilationRegistry;

	Solver->EnqueueCommandImmediate([Proxy, Solver, SlideRegistry, TimeDilationReg, LeafIndices = MoveTemp(LeafTransformIndices), MaxAllowedChunks]()
	{
		Chaos::FPBDRigidsEvolution* Evolution = Solver->GetEvolution();
		if (Evolution == nullptr)
		{
			return;
		}

		Chaos::FRigidClustering& RigidClustering = Evolution->GetRigidClustering();
		TSet<Chaos::FPBDRigidClusteredParticleHandle*> CandidateClustersToDisable;
		TArray<Chaos::FPBDRigidClusteredParticleHandle*> CandidateLeavesToDisable;
		CandidateLeavesToDisable.Reserve(LeafIndices.Num());

		for (const int32 TransformIdx : LeafIndices)
		{
			Chaos::FPBDRigidClusteredParticleHandle* Leaf = Proxy->GetParticle_Internal(TransformIdx);
			if (Leaf == nullptr)
			{
				continue;
			}

			Chaos::FPBDRigidClusteredParticleHandle* Top = Leaf;
			while (Top->Parent() != nullptr)
			{
				Top = Top->Parent();
			}

			// 仅禁用自由动态残骸集群，绝不误删未破坏或仍锚定的宏观建筑结构
			if (!Top->IsDynamic() || Top->IsKinematic() || Top->IsAnchored())
			{
				continue;
			}

			const int32 TopChunkCount = (Top->ClusterIds().NumChildren > 0) ? Top->ClusterIds().NumChildren : 1;
			if (MaxAllowedChunks > 0 && TopChunkCount > MaxAllowedChunks)
			{
				continue;
			}

			if (Top != Leaf && !Top->Disabled())
			{
				CandidateClustersToDisable.Add(Top);
			}
			CandidateLeavesToDisable.Add(Leaf);
		}

		for (Chaos::FPBDRigidClusteredParticleHandle* ClusterParent : CandidateClustersToDisable)
		{
			if (SlideRegistry.IsValid() && ClusterParent->UniqueIdx().IsValid())
			{
				SlideRegistry->RemoveEntriesForParticle_Internal(ClusterParent->UniqueIdx().Idx);
			}
			if (TimeDilationReg.IsValid() && ClusterParent->UniqueIdx().IsValid())
			{
				TimeDilationReg->UnregisterParticle_Internal(ClusterParent->UniqueIdx().Idx);
			}
			RigidClustering.DisableCluster(ClusterParent);
			Solver->GetParticles().MarkTransientDirtyParticle(ClusterParent);
		}

		for (Chaos::FPBDRigidClusteredParticleHandle* Leaf : CandidateLeavesToDisable)
		{
			if (SlideRegistry.IsValid() && Leaf->UniqueIdx().IsValid())
			{
				SlideRegistry->RemoveEntriesForParticle_Internal(Leaf->UniqueIdx().Idx);
			}
			if (TimeDilationReg.IsValid() && Leaf->UniqueIdx().IsValid())
			{
				TimeDilationReg->UnregisterParticle_Internal(Leaf->UniqueIdx().Idx);
			}
			RigidClustering.DisableCluster(Leaf);
			Evolution->DisableParticleWithRemovalEvent(Leaf);
			Solver->GetParticles().MarkTransientDirtyParticle(Leaf);
		}
	});
}

void UChaosSlashDestructionSubsystem::EnsureSmallClusterCleanupTickerActive()
{
	if (!SmallClusterCleanupTickerHandle.IsValid())
	{
		SmallClusterCleanupTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::HandleSmallClusterCleanupTick));
	}
}

void UChaosSlashDestructionSubsystem::StopSmallClusterCleanupTicker()
{
	if (SmallClusterCleanupTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(SmallClusterCleanupTickerHandle);
		SmallClusterCleanupTickerHandle.Reset();
	}
}

bool UChaosSlashDestructionSubsystem::HandleSmallClusterCleanupTick(const float DeltaTime)
{
	TickSmallClusterRemovals(DeltaTime);
	return !PendingSmallClusterRemovals.IsEmpty();
}

int32 UChaosSlashDestructionSubsystem::GetPooledSecondaryDebrisComponentCount() const
{
	int32 TotalCount = 0;
	for (const TPair<TWeakObjectPtr<UNiagaraSystem>, FSecondaryDebrisComponentPool>& Entry : PooledDebrisComponents)
	{
		for (const TWeakObjectPtr<UNiagaraComponent>& WeakComp : Entry.Value.Components)
		{
			if (WeakComp.IsValid())
			{
				++TotalCount;
			}
		}
	}
	return TotalCount;
}

UNiagaraComponent* UChaosSlashDestructionSubsystem::AcquirePooledDebrisComponent(UNiagaraSystem* DebrisSystem, const int32 MaxPoolSize)
{
	if (!IsValid(DebrisSystem))
	{
		return nullptr;
	}

	const int32 ClampedMaxPool = FMath::Max(MaxPoolSize, 1);
	FSecondaryDebrisComponentPool& Pool = PooledDebrisComponents.FindOrAdd(DebrisSystem);
	Pool.Components.RemoveAll([](const TWeakObjectPtr<UNiagaraComponent>& Entry)
	{
		return !Entry.IsValid();
	});

	// 优先复用已自然播完的空闲实例，绝不打断同帧多目标或连斩仍在空中飞散的碎屑
	for (int32 Idx = 0; Idx < Pool.Components.Num(); ++Idx)
	{
		if (UNiagaraComponent* ExistingComp = Pool.Components[Idx].Get(); IsValid(ExistingComp) && !ExistingComp->IsActive())
		{
			Pool.NextCursor = (Idx + 1) % ClampedMaxPool;
			return ExistingComp;
		}
	}

	if (Pool.Components.Num() < ClampedMaxPool)
	{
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

		Pool.Components.Add(NewComp);
		Pool.NextCursor = Pool.Components.Num() % ClampedMaxPool;
		return NewComp;
	}

	const int32 ReuseIdx = Pool.NextCursor % Pool.Components.Num();
	Pool.NextCursor = (ReuseIdx + 1) % Pool.Components.Num();
	return Pool.Components[ReuseIdx].Get();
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
