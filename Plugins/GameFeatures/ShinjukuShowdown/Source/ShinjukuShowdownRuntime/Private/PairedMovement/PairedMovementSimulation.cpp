#include "PairedMovement/PairedMovementSimulation.h"

#include "Chaos/ContactModification.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Engine/World.h"
#include "Framework/Threading.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "PBDRigidsSolver.h"
#include "YanMoverComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedMovementSimulation)

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementSim, Log, All);

namespace
{
	// 仅游戏线程访问，按 UWorld 隔离以支持同进程多端 PIE。
	TMap<TObjectKey<const UWorld>, TArray<TWeakObjectPtr<UPairedMovementInnerBackend>>> GActivePairedBackendsByWorld;

	// 保护同 Solver 下仿真注册表与 Leader 环形历史缓冲读写，禁止在并行仿真阶段访问其他 Sim 的 CurrentState。
	FCriticalSection GPairedSimulationsLock;
	TMap<Chaos::FPhysicsSolver*, TArray<UPairedMovementSimulation*>> GPairedSolverSimulations;
}

UPairedMovementInnerBackend::UPairedMovementInnerBackend()
{
	SimulationClass = UPairedMovementSimulation::StaticClass();
}

UPairedMovementBackendComponent::UPairedMovementBackendComponent()
{
	InnerBackendClass = UPairedMovementInnerBackend::StaticClass();
}

void UPairedMovementInnerBackend::BeginDestroy()
{
	UnregisterActivePairedBackend();
	Super::BeginDestroy();
}

void UPairedMovementInnerBackend::StartBackend()
{
	Super::StartBackend();
	RegisterActivePairedBackend();
}

void UPairedMovementInnerBackend::StopBackend(const EEndPlayReason::Type EndPlayReason)
{
	UnregisterActivePairedBackend();
	CachedPairedState.Clear();
	bHasCachedPairedState = false;
	Super::StopBackend(EndPlayReason);
}

void UPairedMovementInnerBackend::InitSimulation()
{
	Chaos::EnsureIsInGameThreadContext();

	CachedPairedState.Clear();
	bHasCachedPairedState = false;

	if (UMoverComponent* Mover = MoverComponent.Get())
	{
		// 注册 FPairedMovementSyncState 为持久复制同步状态（先去重防止重复初始化）。
		Mover->PersistentSyncStateDataTypes.RemoveAll([](const FMoverDataPersistence& Entry)
		{
			return Entry.RequiredType == FPairedMovementSyncState::StaticStruct();
		});
		Mover->PersistentSyncStateDataTypes.Emplace(FPairedMovementSyncState::StaticStruct(), true);
	}

	Super::InitSimulation();
}

void UPairedMovementInnerBackend::RegisterActivePairedBackend()
{
	Chaos::EnsureIsInGameThreadContext();

	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	const TObjectKey<const UWorld> WorldKey(World);
	if (PairedWorldKey == WorldKey)
	{
		return;
	}

	UnregisterActivePairedBackend();
	GActivePairedBackendsByWorld.FindOrAdd(WorldKey).AddUnique(this);
	PairedWorldKey = WorldKey;
}

void UPairedMovementInnerBackend::UnregisterActivePairedBackend()
{
	if (PairedWorldKey == TObjectKey<const UWorld>())
	{
		return;
	}

	if (TArray<TWeakObjectPtr<UPairedMovementInnerBackend>>* WorldList = GActivePairedBackendsByWorld.Find(PairedWorldKey))
	{
		WorldList->RemoveAllSwap([this](const TWeakObjectPtr<UPairedMovementInnerBackend>& Entry)
		{
			return !Entry.IsValid() || Entry.Get() == this;
		});
		if (WorldList->IsEmpty())
		{
			GActivePairedBackendsByWorld.Remove(PairedWorldKey);
		}
	}

	PairedWorldKey = TObjectKey<const UWorld>();
}

FPairedMovementSyncState UPairedMovementInnerBackend::ResolvePairedStateForGameThread(const FMoverTimeStep& TimeStep) const
{
	if (bHasCachedPairedState)
	{
		return CachedPairedState;
	}

	if (const UMoverComponent* Mover = MoverComponent.Get())
	{
		if (const FPairedMovementSyncState* Sync = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			Sync && Sync->IsActive(TimeStep))
		{
			return *Sync;
		}
	}

	return FPairedMovementSyncState();
}

AActor* UPairedMovementInnerBackend::GetPairedOwnerActor() const
{
	if (const UMoverComponent* Mover = MoverComponent.Get())
	{
		return Mover->GetOwner();
	}
	return GetTypedOuter<AActor>();
}

void UPairedMovementInnerBackend::SyncPairedCollisionIgnoreToLocalSimInput(const FMoverTimeStep& TimeStep)
{
	Chaos::EnsureIsInGameThreadContext();

	if (!Simulation || PairedWorldKey == TObjectKey<const UWorld>())
	{
		return;
	}

	FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput_Mutable().FindMutableDataByType<FChaosMoverSimulationDefaultInputs>();
	if (!SimInputs)
	{
		return;
	}

	const FPairedMovementSyncState SelfState = ResolvePairedStateForGameThread(TimeStep);
	if (!SelfState.IsActive(TimeStep))
	{
		return;
	}

	TArray<TWeakObjectPtr<UPairedMovementInnerBackend>>* WorldList = GActivePairedBackendsByWorld.Find(PairedWorldKey);
	if (!WorldList)
	{
		return;
	}

	for (int32 Index = WorldList->Num() - 1; Index >= 0; --Index)
	{
		const UPairedMovementInnerBackend* OtherBackend = (*WorldList)[Index].Get();
		if (!OtherBackend)
		{
			WorldList->RemoveAtSwap(Index, EAllowShrinking::No);
			continue;
		}
		if (OtherBackend == this)
		{
			continue;
		}

		const FPairedMovementSyncState OtherState = OtherBackend->ResolvePairedStateForGameThread(TimeStep);
		if (!FPairedMovementSyncState::IsComplementaryPair(SelfState, OtherState, TimeStep))
		{
			continue;
		}

		if (const AActor* OtherOwner = OtherBackend->GetPairedOwnerActor())
		{
			SimInputs->CollisionQueryParams.AddIgnoredActor(OtherOwner);
		}
	}
}

void UPairedMovementInnerBackend::ProduceInputData(
	const int32 PhysicsStep,
	const int32 NumSteps,
	const FMoverTimeStep& TimeStep,
	UE::ChaosMover::FSimulationInputData& InputData)
{
	Super::ProduceInputData(PhysicsStep, NumSteps, TimeStep, InputData);

	if (!Simulation || bWantsCreateSim || bWantsDestroySim)
	{
		return;
	}

	SyncPairedCollisionIgnoreToLocalSimInput(TimeStep);
}

void UPairedMovementInnerBackend::ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData)
{
	Super::ConsumeOutputData(TimeStep, OutputData);

	if (OutputData.IsValid())
	{
		if (const FPairedMovementSyncState* Sync = OutputData.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			Sync && Sync->IsActive(TimeStep))
		{
			CachedPairedState = *Sync;
			bHasCachedPairedState = true;
			LastObservedPairedSessionId = Sync->SessionId;
			if (const UWorld* World = GetWorld())
			{
				LastPairedActiveWorldTime = World->GetTimeSeconds();
			}
		}
		else
		{
			CachedPairedState.Clear();
			bHasCachedPairedState = false;
		}
	}
}

void UPairedMovementInnerBackend::OnSimulationRollback(
	const FMoverSyncState& NewSyncState,
	const FMoverTimeStep& NewBaseTimeStep,
	const FMoverTimeStep& InPreRollbackTimeStep)
{
	const UWorld* World = GetWorld();
	const bool bRecentlyPaired = bHasCachedPairedState
		|| (World && (World->GetTimeSeconds() - LastPairedActiveWorldTime) <= 1.5);
	const FPairedMovementSyncState* NewPaired = NewSyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const bool bNewPairedActive = NewPaired && NewPaired->IsActive(NewBaseTimeStep);

	if (bRecentlyPaired || bNewPairedActive)
	{
		const AActor* OwnerActor = GetPairedOwnerActor();
		const FMoverDefaultSyncState* NewDefault = NewSyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
		const FVector NewLoc = NewDefault ? NewDefault->GetLocation_WorldSpace() : FVector::ZeroVector;
		const FVector NewVel = NewDefault ? NewDefault->GetVelocity_WorldSpace() : FVector::ZeroVector;
		const FVector CurActorLoc = IsValid(OwnerActor) ? OwnerActor->GetActorLocation() : NewLoc;
		const double PosErrorCm = FVector::Dist(CurActorLoc, NewLoc);

		UE_LOGF(LogPairedMovementSim, Warning,
			"UPairedMovementInnerBackend::OnSimulationRollback Actor=%ls Role=%ls PreFrame=%d -> NewFrame=%d Mode=%ls Session=%llu NewPairedActive=%d PosErr=%.1fcm NewSpeed2D=%.1f",
			*GetNameSafe(OwnerActor),
			OwnerActor ? *UEnum::GetValueAsString(TEXT("Engine.ENetRole"), OwnerActor->GetLocalRole()) : TEXT("None"),
			InPreRollbackTimeStep.ServerFrame,
			NewBaseTimeStep.ServerFrame,
			*NewSyncState.MovementMode.ToString(),
			bNewPairedActive ? NewPaired->SessionId : LastObservedPairedSessionId,
			bNewPairedActive ? 1 : 0,
			PosErrorCm,
			NewVel.Size2D());
	}

	Super::OnSimulationRollback(NewSyncState, NewBaseTimeStep, InPreRollbackTimeStep);
}

void UPairedMovementSimulation::OnInit()
{
	Super::OnInit();
	ConfirmedSession = FConfirmedSessionRecord();

	if (Solver)
	{
		FScopeLock Lock(&GPairedSimulationsLock);
		GPairedSolverSimulations.FindOrAdd(Solver).AddUnique(this);
	}
}

void UPairedMovementSimulation::OnDeinit()
{
	if (Solver)
	{
		FScopeLock Lock(&GPairedSimulationsLock);
		if (TArray<UPairedMovementSimulation*>* SolverList = GPairedSolverSimulations.Find(Solver))
		{
			SolverList->RemoveSwap(this);
			if (SolverList->IsEmpty())
			{
				GPairedSolverSimulations.Remove(Solver);
			}
		}
	}

	ConfirmedSession = FConfirmedSessionRecord();
	Super::OnDeinit();
}

bool UPairedMovementSimulation::ShouldRestoreActivePairedStateOnRollback(
	const FConfirmedSessionRecord& Record,
	const int32 NewServerFrame,
	const FMoverSyncState& CurrentSyncState)
{
	if (Record.SessionId == 0 || NewServerFrame == INDEX_NONE || Record.StartServerFrame == INDEX_NONE)
	{
		return false;
	}

	// 严格仅当回滚落点位于 (StartServerFrame, ExpirationServerFrame) 内部时才补回：
	// - NewServerFrame == StartServerFrame 由 ApplyAction_Internal 精确重放 START 处理；
	// - NewServerFrame < StartServerFrame 本就处于启动前；
	// - NewServerFrame >= ExpirationServerFrame 已自然到期。
	if (NewServerFrame <= Record.StartServerFrame)
	{
		return false;
	}
	if (Record.ExpirationServerFrame != INDEX_NONE && NewServerFrame >= Record.ExpirationServerFrame)
	{
		return false;
	}
	if (Record.EndedServerFrame != INDEX_NONE && NewServerFrame >= Record.EndedServerFrame)
	{
		return false;
	}

	const FPairedMovementSyncState* CurrentPaired = CurrentSyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (CurrentPaired)
	{
		// 当前状态已活跃（或是更新会话），或权威状态明确携带了本会话已结束标记，均不恢复。
		if (CurrentPaired->SessionId != 0 || CurrentPaired->LastEndedSessionId == Record.SessionId)
		{
			return false;
		}
	}

	return true;
}

bool UPairedMovementSimulation::ShouldClearEndedPairedStateOnRollback(
	const FConfirmedSessionRecord& Record,
	const int32 NewServerFrame,
	const FMoverSyncState& CurrentSyncState)
{
	if (Record.SessionId == 0 || NewServerFrame == INDEX_NONE || Record.EndedServerFrame == INDEX_NONE)
	{
		return false;
	}
	if (NewServerFrame <= Record.EndedServerFrame)
	{
		return false;
	}

	const FPairedMovementSyncState* CurrentPaired = CurrentSyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	return CurrentPaired != nullptr && CurrentPaired->SessionId == Record.SessionId;
}

void UPairedMovementSimulation::ApplyAction_Internal(const TInstancedStruct<FNetworkPhysicsActionPayload>& ActionInstance)
{
	if (const FChaosMoverInstantMovementEffectAction* Action = ActionInstance.GetPtr<FChaosMoverInstantMovementEffectAction>())
	{
		if (Action->Effect.GetScriptStruct() == FPairedMovementControlEffect::StaticStruct())
		{
			if (Solver && Solver->GetEvolution() && Solver->GetEvolution()->IsResimming() && !ShouldResim())
			{
				return;
			}

			TSharedPtr<FInstantMovementEffect> Effect(Action->Effect.Get().Clone());
			// FAsyncNetworkPhysicsComponent::ApplyActionsForFrame 在 ProcessInputs -> OnSimulationRollback 之前精确按目标帧派发 ConfirmedAction，
			// 此时 InternalServerFrame 仍为回滚前帧号；若沿用基类默认 bShouldRollBack=true + InternalServerFrame，
			// 当回滚首帧恰好落在 StartFrame/EndFrame 时会被 RollBackQueuedInstantMovementEffects 当场删掉。
			// 此处显式以 ExecutionFrame=0、bShouldRollBack=false 入队，保证仅在本帧立即执行且不被同帧回滚误删。
			const FScheduledInstantMovementEffect ImmediateScheduled(
				FMoverSchedulingInfo(FMoverTime(0, 0.0), FMoverTime(0, 0.0), /*bIsFixedDt=*/true),
				MoveTemp(Effect));
			QueueInstantMovementEffect_Internal(ImmediateScheduled, /*bShouldRollBack=*/false);
			return;
		}
	}

	Super::ApplyAction_Internal(ActionInstance);
}

void UPairedMovementSimulation::OnSimulationRollback(const FMoverTimeStep& NewTimeStep, const FMoverSyncState& PrevSyncState)
{
	if (NewTimeStep.ServerFrame != INDEX_NONE && ConfirmedSession.SessionId != 0)
	{
		const FPairedMovementSyncState* CurrentPaired = CurrentState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
		if (CurrentPaired && CurrentPaired->LastEndedSessionId == ConfirmedSession.SessionId)
		{
			ConfirmedSession.EndedServerFrame = (ConfirmedSession.EndedServerFrame == INDEX_NONE)
				? NewTimeStep.ServerFrame
				: FMath::Min(ConfirmedSession.EndedServerFrame, NewTimeStep.ServerFrame);
		}
		else if (ShouldRestoreActivePairedStateOnRollback(ConfirmedSession, NewTimeStep.ServerFrame, CurrentState.SyncState))
		{
			// UE NetworkPhysics 默认开启 bAllowRewindToClosestState：当另一名 Actor 触发回滚落到 StartFrame+1 时，
			// 本 Actor 若恰好缺少该帧服务端快照，可能错取回 StartFrame 之前的 Walking 状态且跳过 StartFrame 的 ConfirmedAction。
			// 由于 START 是服务端 Authority ConfirmedAction，落点仍在确认活跃窗内时立刻恢复持久同步态与配对模式，杜绝 1 帧掉出配对模式。
			FPairedMovementSyncState& Restored = CurrentState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FPairedMovementSyncState>();
			Restored = ConfirmedSession.LastActiveState;
			if (const FPairedMovementSyncState* PrevPaired = PrevSyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
				PrevPaired && PrevPaired->SessionId == ConfirmedSession.SessionId)
			{
				Restored.TravelDirection = PrevPaired->TravelDirection;
			}
			if (ConfirmedSession.LastActiveModeName != NAME_None && HasMovementMode(ConfirmedSession.LastActiveModeName))
			{
				CurrentState.SyncState.MovementMode = ConfirmedSession.LastActiveModeName;
			}

			UE_LOGF(LogPairedMovementSim, Log,
				"UPairedMovementSimulation::OnSimulationRollback restored active paired state after closest-state rewind. NewFrame=%d SessionId=%llu StartFrame=%d ExpFrame=%d Mode=%ls",
				NewTimeStep.ServerFrame,
				ConfirmedSession.SessionId,
				ConfirmedSession.StartServerFrame,
				ConfirmedSession.ExpirationServerFrame,
				*CurrentState.SyncState.MovementMode.ToString());
		}
		else if (ShouldClearEndedPairedStateOnRollback(ConfirmedSession, NewTimeStep.ServerFrame, CurrentState.SyncState))
		{
			if (FPairedMovementSyncState* CurPairedMutable = CurrentState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
			{
				CurPairedMutable->Clear();
				CurPairedMutable->LastEndedSessionId = ConfirmedSession.SessionId;
			}
		}
	}

	Super::OnSimulationRollback(NewTimeStep, PrevSyncState);
}

void UPairedMovementSimulation::RecordLeaderFrameSnapshot(
	const uint64 SessionId,
	const int32 ServerFrame,
	const FVector& Location,
	const FVector& Velocity,
	const FVector& Direction)
{
	if (ServerFrame == INDEX_NONE || SessionId == 0)
	{
		return;
	}

	FScopeLock Lock(&GPairedSimulationsLock);
	const int32 Slot = ServerFrame & (LeaderHistoryCapacity - 1);
	FLeaderFrameSnapshot& Snap = LeaderHistory[Slot];
	Snap.SessionId = SessionId;
	Snap.ServerFrame = ServerFrame;
	Snap.Location = Location;
	Snap.Velocity = Velocity;
	Snap.Direction = Direction;
}

void UPairedMovementSimulation::ClearLeaderFrameSnapshot(const int32 ServerFrame)
{
	if (ServerFrame == INDEX_NONE)
	{
		return;
	}

	FScopeLock Lock(&GPairedSimulationsLock);
	const int32 Slot = ServerFrame & (LeaderHistoryCapacity - 1);
	if (LeaderHistory[Slot].ServerFrame == ServerFrame)
	{
		LeaderHistory[Slot].SessionId = 0;
		LeaderHistory[Slot].ServerFrame = INDEX_NONE;
	}
}

bool UPairedMovementSimulation::TryReadRecordedLeaderSnapshot(
	const uint64 SessionId,
	const int32 TargetServerFrame,
	FVector& OutLocation,
	FVector& OutVelocity,
	FVector& OutDirection) const
{
	if (SessionId == 0 || TargetServerFrame == INDEX_NONE)
	{
		return false;
	}

	FScopeLock Lock(&GPairedSimulationsLock);
	const int32 Slot = TargetServerFrame & (LeaderHistoryCapacity - 1);
	const FLeaderFrameSnapshot& Snap = LeaderHistory[Slot];
	if (Snap.SessionId == SessionId && Snap.ServerFrame == TargetServerFrame)
	{
		OutLocation = Snap.Location;
		OutVelocity = Snap.Velocity;
		OutDirection = Snap.Direction;
		return true;
	}
	return false;
}

bool UPairedMovementSimulation::TryGetLeaderState_PhysicsThread(
	const uint64 SessionId,
	const int32 CurrentServerFrame,
	FVector& OutLocation,
	FVector& OutVelocity,
	FVector& OutDirection,
	bool& bOutAlreadyTickedThisFrame) const
{
	if (SessionId == 0 || !Solver || CurrentServerFrame == INDEX_NONE)
	{
		return false;
	}

	FScopeLock Lock(&GPairedSimulationsLock);
	const TArray<UPairedMovementSimulation*>* SolverList = GPairedSolverSimulations.Find(Solver);
	if (!SolverList)
	{
		return false;
	}

	const int32 PrevFrame = CurrentServerFrame - 1;
	if (PrevFrame < 0)
	{
		return false;
	}
	const int32 PrevSlot = PrevFrame & (LeaderHistoryCapacity - 1);

	for (const UPairedMovementSimulation* OtherSim : *SolverList)
	{
		if (!OtherSim || OtherSim == this)
		{
			continue;
		}

		// 严格只读取上一完整物理帧（CurrentServerFrame - 1）的 Leader 快照，绝不偷看 CurrentServerFrame：
		// Chaos::PhysicsParallelFor 中 Leader 与 Follower 的并行执行顺序在 Server/Client 之间并不确定，
		// 偷看当前帧会导致一端命中本帧末态、另一端落入兜底/上一帧，瞬间产生 20cm 分叉并触发回滚。
		const FLeaderFrameSnapshot& PrevSnap = OtherSim->LeaderHistory[PrevSlot];
		if (PrevSnap.SessionId == SessionId && PrevSnap.ServerFrame == PrevFrame)
		{
			OutLocation = PrevSnap.Location;
			OutVelocity = PrevSnap.Velocity;
			OutDirection = PrevSnap.Direction;
			bOutAlreadyTickedThisFrame = false;
			return true;
		}
	}

	return false;
}

void UPairedMovementSimulation::DoSimulationTick(const FMoverTimeStep& TimeStep, FMoverTickStartData& StartData, FMoverTickEndData& EndData)
{
	Super::DoSimulationTick(TimeStep, StartData, EndData);

	if (TimeStep.ServerFrame == INDEX_NONE)
	{
		return;
	}

	const FPairedMovementSyncState* EndPaired = EndData.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (EndPaired && EndPaired->IsActive(TimeStep))
	{
		if (ConfirmedSession.SessionId != EndPaired->SessionId)
		{
			ConfirmedSession = FConfirmedSessionRecord();
			ConfirmedSession.SessionId = EndPaired->SessionId;
			ConfirmedSession.StartServerFrame = EndPaired->StartServerFrame;
			ConfirmedSession.ExpirationServerFrame = EndPaired->ExpirationServerFrame;
		}
		ConfirmedSession.LastActiveState = *EndPaired;
		if (EndData.SyncState.MovementMode == EndPaired->GroundModeName || EndData.SyncState.MovementMode == EndPaired->AirModeName)
		{
			ConfirmedSession.LastActiveModeName = EndData.SyncState.MovementMode;
		}
	}
	else if (EndPaired && EndPaired->LastEndedSessionId != 0 && EndPaired->LastEndedSessionId == ConfirmedSession.SessionId)
	{
		if (ConfirmedSession.EndedServerFrame == INDEX_NONE || TimeStep.ServerFrame < ConfirmedSession.EndedServerFrame)
		{
			ConfirmedSession.EndedServerFrame = TimeStep.ServerFrame;
		}
	}

	if (EndPaired && EndPaired->Role == EPairedMovementRole::Leader && EndPaired->IsActive(TimeStep))
	{
		if (const FMoverDefaultSyncState* EndDefault = EndData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			RecordLeaderFrameSnapshot(
				EndPaired->SessionId,
				TimeStep.ServerFrame,
				EndDefault->GetLocation_WorldSpace(),
				EndDefault->GetVelocity_WorldSpace(),
				EndPaired->TravelDirection);
			return;
		}
	}

	ClearLeaderFrameSnapshot(TimeStep.ServerFrame);
}

void UPairedMovementSimulation::CollectPairedPartners_PhysicsThread(
	const FMoverTimeStep& TimeStep,
	TArray<const UPairedMovementSimulation*, TInlineAllocator<4>>& OutPartners) const
{
	Chaos::EnsureIsInPhysicsThreadContext();

	OutPartners.Reset();
	if (!Solver)
	{
		return;
	}

	const FPairedMovementSyncState* SelfPaired = CurrentState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!SelfPaired || !SelfPaired->IsActive(TimeStep))
	{
		return;
	}

	FScopeLock Lock(&GPairedSimulationsLock);
	const TArray<UPairedMovementSimulation*>* SolverList = GPairedSolverSimulations.Find(Solver);
	if (!SolverList)
	{
		return;
	}

	for (const UPairedMovementSimulation* OtherSim : *SolverList)
	{
		if (!OtherSim || OtherSim == this)
		{
			continue;
		}
		if (const FPairedMovementSyncState* OtherPaired = OtherSim->CurrentState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			OtherPaired && FPairedMovementSyncState::IsComplementaryPair(*SelfPaired, *OtherPaired, TimeStep))
		{
			OutPartners.Add(OtherSim);
		}
	}
}

void UPairedMovementSimulation::OnModifyContacts(
	const FMoverTimeStep& TimeStep,
	const UE::ChaosMover::FSimulationInputData& InputData,
	const UE::ChaosMover::FSimulationOutputData& OutputData,
	Chaos::FCollisionContactModifier& Modifier)
{
	Super::OnModifyContacts(TimeStep, InputData, OutputData, Modifier);

	Chaos::EnsureIsInPhysicsThreadContext();

	const FChaosMoverSimulationDefaultInputs* SimInputs = GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	if (!SimInputs)
	{
		return;
	}

	Chaos::FGeometryParticleHandle* SelfParticle = nullptr;
	{
		Chaos::FReadPhysicsObjectInterface_Internal ReadInterface = Chaos::FPhysicsObjectInternalInterface::GetRead();
		SelfParticle = ReadInterface.GetParticle(SimInputs->PhysicsObject);
	}
	if (!SelfParticle)
	{
		return;
	}

	TArray<const UPairedMovementSimulation*, TInlineAllocator<4>> Partners;
	CollectPairedPartners_PhysicsThread(TimeStep, Partners);
	if (Partners.IsEmpty())
	{
		return;
	}

	TArray<const Chaos::FGeometryParticleHandle*, TInlineAllocator<4>> PartnerParticles;
	for (const UPairedMovementSimulation* PartnerSim : Partners)
	{
		if (const Chaos::FPBDRigidParticleHandle* PartnerParticle = PartnerSim ? PartnerSim->GetControlledParticle() : nullptr)
		{
			PartnerParticles.Add(PartnerParticle);
		}
	}
	if (PartnerParticles.IsEmpty())
	{
		return;
	}

	for (Chaos::FContactPairModifier& PairModifier : Modifier.GetContacts(SelfParticle))
	{
		const auto ParticlePair = PairModifier.GetParticlePair();
		const Chaos::FGeometryParticleHandle* OtherParticle = (ParticlePair[0] == SelfParticle) ? ParticlePair[1] : ParticlePair[0];
		if (PartnerParticles.Contains(OtherParticle))
		{
			PairModifier.Disable();
		}
	}
}
