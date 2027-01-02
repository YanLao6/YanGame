#include "RollbackInteraction/RollbackInteractionSimulation.h"

#include "Chaos/ContactModification.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/ResimConsoleVariables.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "Engine/World.h"
#include "Framework/Threading.h"
#include "GameFramework/Actor.h"
#include "Hero/YanHealthComponent.h"
#include "Misc/ScopeLock.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MovementMode.h"
#include "PBDRigidsSolver.h"
#include "RollbackInteraction/RollbackInteractionComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RollbackInteractionSimulation)

DEFINE_LOG_CATEGORY_STATIC(LogRollbackInteractionSim, Log, All);

const FName UChaosRollbackThrowMode::ModeName(TEXT("RollbackThrow"));

namespace
{
	struct FSolverWorldCache
	{
		int32 Frame = INDEX_NONE;
		bool bResimulating = false;
		uint64 RollbackEpoch = 0;
		TMap<uint32, FRollbackCombatantStepResult> Results;
	};

	struct FRollbackSolverRegistryEntry
	{
		TArray<URollbackInteractionSimulation*> Simulations;
		uint64 RollbackEpoch = 1;
		FSolverWorldCache Cache;
	};

	FCriticalSection GRollbackSimulationsLock;
	TMap<Chaos::FPhysicsSolver*, FRollbackSolverRegistryEntry> GRollbackSolvers;

	FMoverDataCollection MakeLockedThrowInputs(const FMoverDataCollection& SourceInputs)
	{
		FMoverDataCollection Locked;
		Locked.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
		if (const FRollbackInteractionInputs* InteractionInput = SourceInputs.FindDataByType<FRollbackInteractionInputs>())
		{
			Locked.FindOrAddMutableDataByType<FRollbackInteractionInputs>() = *InteractionInput;
		}
		return Locked;
	}
}

UChaosRollbackThrowMode::UChaosRollbackThrowMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	MoveSource = nullptr;
	Transitions.Reset();
	GameplayTags.RemoveTag(Mover_IsInAir);
	GameplayTags.RemoveTag(Mover_IsFlying);
	GameplayTags.AddTag(RollbackInteractionTags::Mover_ShinjukuShowdown_RollbackThrow);
}

void UChaosRollbackThrowMode::GenerateMove_Implementation(
	const FMoverSimContext& SimContext,
	const FMoverTickStartData& StartState,
	const FMoverTimeStep& TimeStep,
	FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();
	const FRollbackInteractionSyncState* Interaction = StartState.SyncState.SyncStateCollection.FindDataByType<FRollbackInteractionSyncState>();
	const FMoverDefaultSyncState* DefaultState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!Interaction || !DefaultState || !Interaction->IsThrowMovementLocked() || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.bHasDirIntent = true;
	OutProposedMove.DirectionIntent = Interaction->Forward;
	OutProposedMove.LinearVelocity = ((Interaction->TargetLocation - DefaultState->GetLocation_WorldSpace()) / static_cast<double>(DeltaSeconds))
		.GetClampedToMaxSize(static_cast<double>(FMath::Max(1.0f, MaxCorrectionSpeed)));
	OutProposedMove.AngularVelocityDegrees = FVector(
		0.0,
		0.0,
		FMath::FindDeltaAngleDegrees(DefaultState->GetOrientation_WorldSpace().Yaw, static_cast<double>(Interaction->TargetYaw)) / static_cast<double>(DeltaSeconds));
}

void UChaosRollbackThrowMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	Super::SimulationTick_Implementation(Params, OutputState);
}

URollbackInteractionInnerBackend::URollbackInteractionInnerBackend()
{
	SimulationClass = URollbackInteractionSimulation::StaticClass();
}

URollbackInteractionBackendComponent::URollbackInteractionBackendComponent()
{
	InnerBackendClass = URollbackInteractionInnerBackend::StaticClass();
}

void URollbackInteractionInnerBackend::InitSimulation()
{
	Chaos::EnsureIsInGameThreadContext();

	if (UMoverComponent* Mover = MoverComponent.Get())
	{
		Mover->PersistentSyncStateDataTypes.RemoveAll([](const FMoverDataPersistence& Entry)
		{
			return Entry.RequiredType == FRollbackInteractionSyncState::StaticStruct();
		});
		Mover->PersistentSyncStateDataTypes.Emplace(FRollbackInteractionSyncState::StaticStruct(), true);

		if (AActor* Owner = Mover->GetOwner())
		{
			InteractionComponent = Owner->FindComponentByClass<URollbackInteractionComponent>();
		}
	}

	// Super::InitSimulation() 会注册 FPairedMovementSyncState 并启动 ChaosMover 仿真。
	Super::InitSimulation();
}

void URollbackInteractionInnerBackend::ProduceInputData(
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

	URollbackInteractionComponent* Comp = InteractionComponent.Get();
	if (!IsValid(Comp))
	{
		if (const UMoverComponent* Mover = MoverComponent.Get())
		{
			if (AActor* Owner = Mover->GetOwner())
			{
				Comp = Owner->FindComponentByClass<URollbackInteractionComponent>();
				InteractionComponent = Comp;
			}
		}
	}

	if (!IsValid(Comp))
	{
		return;
	}

	// 在游戏线程将稳定 CombatantId、存活状态与已解析规则表注入 LocalSimInput，确保物理线程零 UObject 访问。
	FRollbackInteractionLocalSimInput& LocalInput = Simulation->GetLocalSimInput_Mutable().FindOrAddMutableDataByType<FRollbackInteractionLocalSimInput>();
	LocalInput.CombatantId = Comp->CombatantId;
	const AActor* OwnerActor = Comp->GetOwner();
	const UYanHealthComponent* HealthComp = IsValid(OwnerActor) ? UYanHealthComponent::FindHealthComponent(OwnerActor) : nullptr;
	LocalInput.bIsDeadOrDying = IsValid(HealthComp) && HealthComp->IsDeadOrDying();
	LocalInput.ActionRules = Comp->BuildResolvedActionRules();

	// 若当前处于 Throw 双人配对阶段，也在游戏线程将搭档加入 CollisionQueryParams 忽略列表。
	if (Comp->InteractionState.IsInPairedPhase() && Comp->InteractionState.PartnerCombatantId != 0)
	{
		if (FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput_Mutable().FindMutableDataByType<FChaosMoverSimulationDefaultInputs>())
		{
			if (const AActor* PartnerActor = URollbackInteractionComponent::FindActorByCombatantId_GameThread(GetWorld(), Comp->InteractionState.PartnerCombatantId))
			{
				SimInputs->CollisionQueryParams.AddIgnoredActor(PartnerActor);
			}
		}
	}
}

void URollbackInteractionInnerBackend::FinalizeFrame(const double ResultsTimeInMs)
{
	Super::FinalizeFrame(ResultsTimeInMs);

	if (bWantsCreateSim || !CanTick())
	{
		return;
	}

	URollbackInteractionComponent* Comp = InteractionComponent.Get();
	const UMoverComponent* Mover = MoverComponent.Get();
	if (!IsValid(Comp) || !IsValid(Mover))
	{
		if (IsValid(Mover))
		{
			if (AActor* Owner = Mover->GetOwner())
			{
				Comp = Owner->FindComponentByClass<URollbackInteractionComponent>();
				InteractionComponent = Comp;
			}
		}
	}

	if (!IsValid(Comp) || !IsValid(Mover))
	{
		return;
	}

	const FMoverTimeStep& FinalTimeStep = Mover->GetLastTimeStep();
	const FMoverSyncState& FinalSyncState = Mover->GetSyncState();

	// 使用与 Chaos 胶囊体渲染插值完全同源的连续亚帧时间偏移，消除 60Hz 物理步与高帧率渲染间的阶梯抖动，
	// 且 FinalizeFrame 永不输出 Resim 历史中间帧，彻底避免无害回滚导致蒙太奇闪断重播。
	double SubFrameOffsetMs = 0.0;
	if (const Chaos::FPhysicsSolver* PhysicsSolver = GetPhysicsSolver())
	{
		const double AtBaseTimeMs = ResultsTimeInMs - PhysicsSolver->GetAsyncDeltaTime() * 1000.0;
		const double MaxStepMs = static_cast<double>(FMath::Max(FinalTimeStep.StepMs, 0.0f));
		SubFrameOffsetMs = FMath::Clamp(AtBaseTimeMs - FinalTimeStep.BaseSimTimeMs, 0.0, MaxStepMs);
	}

	Comp->ConsumeRollbackOutput(FinalTimeStep, FinalSyncState, SubFrameOffsetMs);
}

AActor* URollbackInteractionSimulation::FindCombatantActorById_GameThread(const UWorld* World, const uint32 CombatantId)
{
	return URollbackInteractionComponent::FindActorByCombatantId_GameThread(World, CombatantId);
}

void URollbackInteractionSimulation::RecordCombatantSnapshot(const FRollbackCombatantSnapshot& Snapshot)
{
	if (Snapshot.CapturedServerFrame < 0 || Snapshot.CombatantId == 0)
	{
		return;
	}

	FScopeLock Lock(&GRollbackSimulationsLock);
	const int32 Slot = Snapshot.CapturedServerFrame & (CombatantHistoryCapacity - 1);
	CombatantHistory[Slot] = Snapshot;
}

bool URollbackInteractionSimulation::TryReadCombatantSnapshot(const int32 TargetServerFrame, FRollbackCombatantSnapshot& OutSnapshot) const
{
	if (TargetServerFrame < 0)
	{
		return false;
	}

	FScopeLock Lock(&GRollbackSimulationsLock);
	const int32 Slot = TargetServerFrame & (CombatantHistoryCapacity - 1);
	const FRollbackCombatantSnapshot& Entry = CombatantHistory[Slot];
	if (Entry.CapturedServerFrame == TargetServerFrame && Entry.CombatantId != 0)
	{
		OutSnapshot = Entry;
		return true;
	}
	return false;
}

void URollbackInteractionSimulation::OnInit()
{
	Super::OnInit();
	bHasFrameStepResult = false;
	CachedCombatantId = 0;

	if (Solver)
	{
		FScopeLock Lock(&GRollbackSimulationsLock);
		GRollbackSolvers.FindOrAdd(Solver).Simulations.AddUnique(this);
	}
}

void URollbackInteractionSimulation::OnDeinit()
{
	if (Solver)
	{
		FScopeLock Lock(&GRollbackSimulationsLock);
		if (FRollbackSolverRegistryEntry* Entry = GRollbackSolvers.Find(Solver))
		{
			Entry->Simulations.RemoveSwap(this);
			++Entry->RollbackEpoch;
			if (Entry->Simulations.IsEmpty())
			{
				GRollbackSolvers.Remove(Solver);
			}
		}
	}

	bHasFrameStepResult = false;
	CachedCombatantId = 0;
	Super::OnDeinit();
}

FRollbackCombatantSnapshot URollbackInteractionSimulation::BuildSnapshotFromCurrentState(
	const int32 CapturedFrame,
	const FMoverSyncState& SyncState,
	const FMoverInputCmdContext& InputCmd) const
{
	FRollbackCombatantSnapshot Snap;
	Snap.CapturedServerFrame = CapturedFrame;

	const FRollbackInteractionLocalSimInput* LocalInput = GetLocalSimInput().FindDataByType<FRollbackInteractionLocalSimInput>();
	Snap.CombatantId = LocalInput ? LocalInput->CombatantId : CachedCombatantId;
	if (LocalInput)
	{
		Snap.ActionRules = LocalInput->ActionRules;
	}

	// 优先读取 UChaosMoverSimulation::BuildNetInputData（原始 NetInputCmd）：
	// UYanChaosMoverSimulation::BuildServerInputCollection 在服务端远端玩家上会按白名单剥离自定义输入结构体，
	// 导致 CurrentState.InputCmd 在 DoSimulationTick 末已丢失 FRollbackInteractionInputs。
	FMoverInputCmdContext RawNetInputs;
	BuildNetInputData(RawNetInputs);
	if (const FRollbackInteractionInputs* NetInteractionInput = RawNetInputs.InputCollection.FindDataByType<FRollbackInteractionInputs>())
	{
		Snap.Input = *NetInteractionInput;
	}
	else if (const FRollbackInteractionInputs* InteractionInput = InputCmd.InputCollection.FindDataByType<FRollbackInteractionInputs>())
	{
		Snap.Input = *InteractionInput;
	}

	if (const FRollbackInteractionSyncState* InteractionState = SyncState.SyncStateCollection.FindDataByType<FRollbackInteractionSyncState>())
	{
		Snap.State = *InteractionState;
	}

	if (const FPairedMovementSyncState* Paired = SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>())
	{
		Snap.PairedState = *Paired;
	}

	const Chaos::FPBDRigidParticleHandle* Particle = GetControlledParticle();
	const bool bDead = LocalInput ? LocalInput->bIsDeadOrDying : false;
	Snap.bAvailable = (Snap.CombatantId != 0)
		&& !bDead
		&& Particle != nullptr
		&& !IsNonResimSimProxy()
		&& !Chaos::ResimConsoleVars::bIsBubbleResimEnabled;

	if (const FMoverDefaultSyncState* DefaultSync = SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
	{
		Snap.Location = DefaultSync->GetLocation_WorldSpace();
		Snap.Velocity = DefaultSync->GetVelocity_WorldSpace();
		Snap.Forward = DefaultSync->GetOrientation_WorldSpace().Vector().GetSafeNormal2D();
	}
	else if (Particle)
	{
		Snap.Location = Particle->GetX();
		Snap.Velocity = Particle->GetV();
		Snap.Forward = FQuat(Particle->GetR()).GetForwardVector().GetSafeNormal2D();
	}

	if (Snap.Forward.IsNearlyZero())
	{
		Snap.Forward = FVector::ForwardVector;
	}

	Snap.ControlForward = Snap.Forward;
	if (const FCharacterDefaultInputs* CharInputs = InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>())
	{
		const FVector CtrlFwd = CharInputs->ControlRotation.Vector().GetSafeNormal2D();
		if (!CtrlFwd.IsNearlyZero())
		{
			Snap.ControlForward = CtrlFwd;
		}
	}

	const TStrongObjectPtr<const UBaseMovementMode> Mode = FindMovementModeByName(SyncState.MovementMode).Pin();
	Snap.bGrounded = Mode.IsValid() && Mode->HasGameplayTag(Mover_IsOnGround, true);
	if (SyncState.MovementMode == UChaosRollbackThrowMode::ModeName
		&& Snap.State.IsThrowMovementLocked()
		&& Snap.State.Phase != ERollbackInteractionPhase::Holding
		&& Snap.State.Phase != ERollbackInteractionPhase::Throwing)
	{
		Snap.bGrounded = true;
	}

	return Snap;
}

void URollbackInteractionSimulation::MirrorPartnerSnapshotOnRollback(
	const int32 PreRewindFrame,
	const FRollbackInteractionSyncState* PrevSelfState,
	const FRollbackCombatantSnapshot& RewoundSelfSnap,
	FRollbackCombatantSnapshot& InOutPartnerSnap)
{
	if (PreRewindFrame < 0 || RewoundSelfSnap.CombatantId == 0 || InOutPartnerSnap.CombatantId == 0)
	{
		return;
	}

	const FRollbackInteractionSyncState& SelfState = RewoundSelfSnap.State;
	if (SelfState.IsInPairedPhase() && SelfState.PartnerCombatantId == InOutPartnerSnap.CombatantId)
	{
		FRollbackInteractionSyncState& PartnerState = InOutPartnerSnap.State;
		const bool bAlreadyAligned = (InOutPartnerSnap.CapturedServerFrame == PreRewindFrame)
			&& PartnerState.IsInPairedPhase()
			&& PartnerState.bIsFollower == !SelfState.bIsFollower
			&& PartnerState.PartnerCombatantId == RewoundSelfSnap.CombatantId
			&& PartnerState.ActiveSessionId == SelfState.ActiveSessionId
			&& PartnerState.Phase == SelfState.Phase
			&& PartnerState.Style == SelfState.Style
			&& PartnerState.PhaseStartFrame == SelfState.PhaseStartFrame
			&& PartnerState.GrabFrame == SelfState.GrabFrame
			&& PartnerState.AttackSequence == SelfState.AttackSequence;

		if (!bAlreadyAligned)
		{
			const uint32 PreservedInputSeq = PartnerState.LastInputSequence;
			TArray<FRollbackInteractionCompletion> PreservedCompletions = MoveTemp(PartnerState.Completions);
			const FVector PreservedStartLoc = PartnerState.IsInPairedPhase()
				? PartnerState.StartLocation
				: InOutPartnerSnap.Location;

			PartnerState = SelfState;
			PartnerState.bIsFollower = !SelfState.bIsFollower;
			PartnerState.PartnerCombatantId = RewoundSelfSnap.CombatantId;
			PartnerState.LastInputSequence = PreservedInputSeq;
			PartnerState.Completions = MoveTemp(PreservedCompletions);
			PartnerState.StartLocation = PreservedStartLoc;
			InOutPartnerSnap.CapturedServerFrame = PreRewindFrame;
		}
		return;
	}

	// 服务端否决了客户端误预测配对：若搭档在同帧仍残留同一旧会话，一并清回 Idle 避免反向复活。
	if (PrevSelfState
		&& PrevSelfState->IsInPairedPhase()
		&& PrevSelfState->ActiveSessionId != 0
		&& !SelfState.IsInPairedPhase()
		&& InOutPartnerSnap.State.IsInPairedPhase()
		&& InOutPartnerSnap.State.ActiveSessionId == PrevSelfState->ActiveSessionId)
	{
		InOutPartnerSnap.State.ResetInteraction();
		InOutPartnerSnap.CapturedServerFrame = PreRewindFrame;
	}
}

void URollbackInteractionSimulation::OnSimulationRollback(const FMoverTimeStep& NewTimeStep, const FMoverSyncState& PrevSyncState)
{
	// 预测型回滚交互严禁被基类 ConfirmedSession 覆盖回旧活跃态，直接调用 UYanChaosMoverSimulation 回滚重置状态机。
	UYanChaosMoverSimulation::OnSimulationRollback(NewTimeStep, PrevSyncState);

	if (NewTimeStep.ServerFrame <= 0 || !Solver)
	{
		return;
	}

	const int32 PreRewindFrame = NewTimeStep.ServerFrame - 1;
	const int32 PreRewindSlot = PreRewindFrame & (CombatantHistoryCapacity - 1);
	FRollbackCombatantSnapshot RewoundSnap = BuildSnapshotFromCurrentState(PreRewindFrame, CurrentState.SyncState, CurrentState.InputCmd);

	const FRollbackInteractionSyncState* PrevInteraction = PrevSyncState.SyncStateCollection.FindDataByType<FRollbackInteractionSyncState>();
	const FMoverDefaultSyncState* PrevDefault = PrevSyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FMoverDefaultSyncState* NewDefault = CurrentState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if ((PrevInteraction && PrevInteraction->IsBusy()) || RewoundSnap.State.IsBusy())
	{
		const double LocDiff = (PrevDefault && NewDefault)
			? FVector::Dist(PrevDefault->GetLocation_WorldSpace(), NewDefault->GetLocation_WorldSpace())
			: -1.0;
		const double AnchorDiff = PrevInteraction
			? FVector::Dist(PrevInteraction->Anchor, RewoundSnap.State.Anchor)
			: -1.0;
		UE_LOGF(LogRollbackInteractionSim, Log,
			"URollbackInteractionSimulation::OnSimulationRollback CombatantId=%u NewFrame=%d Phase=%u->%u GrabFrame=%d->%d LocDiff=%.1f AnchorDiff=%.1f",
			RewoundSnap.CombatantId,
			NewTimeStep.ServerFrame,
			PrevInteraction ? static_cast<uint32>(PrevInteraction->Phase) : 0u,
			static_cast<uint32>(RewoundSnap.State.Phase),
			PrevInteraction ? PrevInteraction->GrabFrame : INDEX_NONE,
			RewoundSnap.State.GrabFrame,
			LocDiff,
			AnchorDiff);
	}

	FScopeLock Lock(&GRollbackSimulationsLock);
	if (RewoundSnap.CombatantId != 0)
	{
		CachedCombatantId = RewoundSnap.CombatantId;
		CombatantHistory[PreRewindSlot] = RewoundSnap;
	}

	if (FRollbackSolverRegistryEntry* Entry = GRollbackSolvers.Find(Solver))
	{
		// 双 Actor 独立网络通道下，单边收到权威配对回滚包时立即镜像对齐搭档历史快照，杜绝 StepWorld 误杀整对进入乒乓循环。
		const uint32 PartnerIdToSync = RewoundSnap.State.IsInPairedPhase()
			? RewoundSnap.State.PartnerCombatantId
			: ((PrevInteraction && PrevInteraction->IsInPairedPhase()) ? PrevInteraction->PartnerCombatantId : 0u);
		if (PartnerIdToSync != 0 && RewoundSnap.CombatantId != 0)
		{
			for (URollbackInteractionSimulation* OtherSim : Entry->Simulations)
			{
				if (!OtherSim || OtherSim == this)
				{
					continue;
				}
				const uint32 OtherId = (OtherSim->CachedCombatantId != 0)
					? OtherSim->CachedCombatantId
					: OtherSim->CombatantHistory[PreRewindSlot].CombatantId;
				if (OtherId != PartnerIdToSync)
				{
					continue;
				}

				FRollbackCombatantSnapshot& PartnerSnap = OtherSim->CombatantHistory[PreRewindSlot];
				if (PartnerSnap.CombatantId == 0)
				{
					PartnerSnap.CombatantId = OtherId;
				}
				MirrorPartnerSnapshotOnRollback(PreRewindFrame, PrevInteraction, RewoundSnap, PartnerSnap);
				break;
			}
		}

		++Entry->RollbackEpoch;
	}
}

bool URollbackInteractionSimulation::ResolveStepResult(const FMoverTimeStep& TimeStep, FRollbackCombatantStepResult& OutResult)
{
	const FRollbackInteractionLocalSimInput* LocalInput = GetLocalSimInput().FindDataByType<FRollbackInteractionLocalSimInput>();
	const uint32 SelfId = LocalInput ? LocalInput->CombatantId : CachedCombatantId;
	if (SelfId != 0)
	{
		CachedCombatantId = SelfId;
	}

	if (SelfId == 0 || !Solver || TimeStep.ServerFrame <= 0)
	{
		return false;
	}

	const int32 PrevFrame = TimeStep.ServerFrame - 1;
	const int32 PrevSlot = PrevFrame & (CombatantHistoryCapacity - 1);

	FScopeLock Lock(&GRollbackSimulationsLock);
	FRollbackSolverRegistryEntry* Entry = GRollbackSolvers.Find(Solver);
	if (!Entry)
	{
		return false;
	}

	// 同 Solver 同帧仅执行一次确定性 N 人裁决，仅读取不可变的 ServerFrame - 1 快照，零并行数据竞争。
	if (Entry->Cache.Frame != TimeStep.ServerFrame
		|| Entry->Cache.bResimulating != TimeStep.bIsResimulating
		|| Entry->Cache.RollbackEpoch != Entry->RollbackEpoch)
	{
		TArray<FRollbackCombatantSnapshot, TInlineAllocator<16>> PrevSnapshots;
		PrevSnapshots.Reserve(Entry->Simulations.Num());
		for (const URollbackInteractionSimulation* Sim : Entry->Simulations)
		{
			if (!Sim)
			{
				continue;
			}
			const FRollbackCombatantSnapshot& CachedSnap = Sim->CombatantHistory[PrevSlot];
			if (CachedSnap.CapturedServerFrame == PrevFrame && CachedSnap.CombatantId != 0)
			{
				FRollbackCombatantSnapshot Snap = CachedSnap;

				// 叠加本帧经 OnProcessInputs_Internal 并行屏障固化后的只读网络输入，实现 0 帧输入延迟且杜绝回滚首帧丢输入。
				FMoverInputCmdContext CurrentNetInputs;
				Sim->BuildNetInputData(CurrentNetInputs);
				if (const FRollbackInteractionInputs* NetInteractionInput = CurrentNetInputs.InputCollection.FindDataByType<FRollbackInteractionInputs>())
				{
					Snap.Input = *NetInteractionInput;
				}
				if (const FCharacterDefaultInputs* NetCharInputs = CurrentNetInputs.InputCollection.FindDataByType<FCharacterDefaultInputs>())
				{
					const FVector CtrlFwd = NetCharInputs->ControlRotation.Vector().GetSafeNormal2D();
					if (!CtrlFwd.IsNearlyZero())
					{
						Snap.ControlForward = CtrlFwd;
					}
				}

				PrevSnapshots.Add(MoveTemp(Snap));
			}
		}

		Entry->Cache.Results.Reset();
		RollbackInteraction::StepWorld(TimeStep.ServerFrame, TimeStep.StepMs, PrevSnapshots, Entry->Cache.Results);
		Entry->Cache.Frame = TimeStep.ServerFrame;
		Entry->Cache.bResimulating = TimeStep.bIsResimulating;
		Entry->Cache.RollbackEpoch = Entry->RollbackEpoch;
	}

	if (const FRollbackCombatantStepResult* Found = Entry->Cache.Results.Find(SelfId))
	{
		OutResult = *Found;
		return true;
	}

	return false;
}

void URollbackInteractionSimulation::ApplyPairedCarryExitLaunch(FMoverSyncState& SyncState, const FPairedMovementSyncState& EndingPairedState)
{
	const FPairedFollowerLaunchParams& LaunchParams = EndingPairedState.Params.FollowerLaunchParams;
	const bool bLaunchFollower = (EndingPairedState.Role == EPairedMovementRole::Follower) && LaunchParams.bEnableFollowerExitLaunch;
	const bool bLaunchLeader = (EndingPairedState.Role == EPairedMovementRole::Leader)
		&& LaunchParams.bEnableFollowerExitLaunch
		&& (LaunchParams.LeaderExitVelocityScale > UE_SMALL_NUMBER);

	if (FPairedMovementSyncState* MutablePaired = SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
	{
		const uint64 EndedId = EndingPairedState.SessionId;
		MutablePaired->Clear();
		MutablePaired->LastEndedSessionId = EndedId;
		MutablePaired->bLastExitLaunched = bLaunchFollower;
	}

	if (FMoverDefaultSyncState* DefaultSync = SyncState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
	{
		const FVector PriorVel = DefaultSync->GetVelocity_WorldSpace();
		FVector ExitVel = FVector::ZeroVector;
		if (bLaunchFollower)
		{
			ExitVel = PairedMovementMath::ComputeFollowerExitLaunchVelocity(
				PriorVel,
				EndingPairedState.TravelDirection,
				EndingPairedState.CurrentSpeed,
				EndingPairedState.WallState,
				EndingPairedState.WallNormal,
				LaunchParams);
		}
		else if (bLaunchLeader)
		{
			ExitVel = PairedMovementMath::ComputeLeaderExitLaunchVelocity(
				PriorVel,
				EndingPairedState.TravelDirection,
				EndingPairedState.CurrentSpeed,
				EndingPairedState.WallState,
				EndingPairedState.WallNormal,
				LaunchParams);
			if (FPairedMovementSyncState* MutablePaired = SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
			{
				MutablePaired->bLastExitLaunched = (ExitVel.Z >= 120.0);
			}
		}
		else
		{
			ExitVel = FVector(0.0, 0.0, FMath::Min(0.0, PriorVel.Z));
		}

		DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
		DefaultSync->SetTransforms_WorldSpace(
			DefaultSync->GetLocation_WorldSpace(),
			DefaultSync->GetOrientation_WorldSpace(),
			ExitVel,
			FVector::ZeroVector,
			/*MovementBase=*/nullptr,
			NAME_None);
	}
}

void URollbackInteractionSimulation::ApplyPairedCarryBridge(const FMoverTimeStep& TimeStep, const FRollbackCombatantStepResult& StepResult)
{
	if (StepResult.bStartPairedMovement)
	{
		const FRollbackInteractionActionRule& Rule = StepResult.ActiveRule;
		FPairedMovementMotionParams EffectiveParams = Rule.PairedMotionParams;
		EffectiveParams.FollowerMaxTrackingSpeed = FMath::Max(
			EffectiveParams.FollowerMaxTrackingSpeed,
			PairedMovementMath::ResolveMaxPossibleSpeed(EffectiveParams) * 1.6f);

		const bool bStationary = Rule.bLeaderStationary;
		FVector InitialVelocity = FVector::ZeroVector;
		float InitialSpeed = 0.0f;
		if (!bStationary)
		{
			float GroundMin = 0.0f;
			float UnusedMax = 0.0f;
			float UnusedAccel = 0.0f;
			PairedMovementMath::ResolveSpeedProfile(EPairedWallState::None, EffectiveParams, GroundMin, UnusedMax, UnusedAccel);
			InitialSpeed = GroundMin;
			InitialVelocity = StepResult.InitialDirection * static_cast<double>(GroundMin);
		}

		FVector UnusedLeaderEnd = FVector::ZeroVector;
		FVector InitialAnchorLocation = StepResult.LeaderAnchorLocation;
		float InitialFollowerYaw = static_cast<float>(StepResult.InitialDirection.Rotation().Yaw);
		PairedMovementMath::ComputeFollowerAnchor(
			StepResult.LeaderAnchorLocation,
			InitialVelocity,
			StepResult.InitialDirection,
			/*bLeaderAlreadyTickedThisFrame=*/true,
			EPairedWallState::None,
			EffectiveParams,
			/*DeltaSeconds=*/0.0f,
			UnusedLeaderEnd,
			InitialAnchorLocation,
			InitialFollowerYaw,
			bStationary);

		FPairedMovementSyncState& Paired = CurrentState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FPairedMovementSyncState>();
		Paired.Clear();
		Paired.SessionId = StepResult.NextState.ActiveSessionId;
		Paired.bLeaderStationary = bStationary;
		Paired.Role = StepResult.NextState.bIsFollower ? EPairedMovementRole::Follower : EPairedMovementRole::Leader;
		Paired.GroundModeName = StepResult.NextState.bIsFollower ? Rule.FollowerModeName : Rule.LeaderGroundModeName;
		Paired.AirModeName = StepResult.NextState.bIsFollower ? Rule.FollowerModeName : Rule.LeaderAirModeName;
		Paired.WallModeName = StepResult.NextState.bIsFollower ? Rule.FollowerModeName : Rule.LeaderWallModeName;
		Paired.ExitModeName = Rule.ExitModeName;
		Paired.StartServerFrame = TimeStep.ServerFrame;
		const float SafeStepMs = FMath::Max(TimeStep.StepMs, 1.0f);
		const int32 DurationFrames = FMath::Max(1, FMath::RoundToInt(FMath::Max(0.1f, EffectiveParams.MaxDurationSeconds) * 1000.0f / SafeStepMs));
		Paired.ExpirationServerFrame = TimeStep.ServerFrame + DurationFrames;
		Paired.StartSimTimeMs = TimeStep.BaseSimTimeMs;
		Paired.ExpirationSimTimeMs = TimeStep.BaseSimTimeMs + static_cast<double>(EffectiveParams.MaxDurationSeconds) * 1000.0;
		Paired.TravelDirection = StepResult.InitialDirection;
		Paired.CurrentSpeed = InitialSpeed;
		Paired.FallbackAnchorLocation = InitialAnchorLocation;
		Paired.FallbackAnchorVelocity = InitialVelocity;
		Paired.FallbackFacingYaw = InitialFollowerYaw;
		Paired.Params = EffectiveParams;

		if (bStationary && Paired.Role == EPairedMovementRole::Leader)
		{
			if (FMoverDefaultSyncState* DefaultSync = CurrentState.SyncState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
			{
				DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
				DefaultSync->SetTransforms_WorldSpace(
					DefaultSync->GetLocation_WorldSpace(),
					DefaultSync->GetOrientation_WorldSpace(),
					FVector::ZeroVector,
					FVector::ZeroVector,
					/*MovementBase=*/nullptr,
					NAME_None);
			}
		}

		// 首帧写入 Leader 快照，确保同帧/下帧 Follower 零空窗追踪。
		if (Paired.Role == EPairedMovementRole::Leader)
		{
			RecordLeaderFrameSnapshot(
				Paired.SessionId,
				TimeStep.ServerFrame - 1,
				StepResult.LeaderAnchorLocation,
				InitialVelocity,
				Paired.TravelDirection,
				EPairedWallState::None,
				FVector::ZeroVector,
				Paired.CurrentSpeed,
				/*bSessionEnded=*/false,
				EPairedMovementPhase::Active,
				Paired.ExpirationServerFrame,
				bStationary);
		}
	}
	else if (StepResult.bPromotePairedWallFinish)
	{
		if (FPairedMovementSyncState* Paired = CurrentState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
			Paired && Paired->SessionId != 0 && !Paired->IsInWallFinish())
		{
			const float FinishDuration = Paired->Params.WallParams.WallFinishDurationSeconds;
			if (Paired->TryPromoteToWallFinish(TimeStep.ServerFrame, TimeStep.BaseSimTimeMs, TimeStep.StepMs, FinishDuration))
			{
				if (FMoverDefaultSyncState* DefaultSync = CurrentState.SyncState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
				{
					DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
					DefaultSync->SetTransforms_WorldSpace(
						DefaultSync->GetLocation_WorldSpace(),
						DefaultSync->GetOrientation_WorldSpace(),
						FVector::ZeroVector,
						FVector::ZeroVector,
						/*MovementBase=*/nullptr,
						NAME_None);
				}
			}
		}
	}
	else if (StepResult.bEndPairedMovement)
	{
		if (const FPairedMovementSyncState* Existing = CurrentState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			Existing && Existing->SessionId != 0)
		{
			const FPairedMovementSyncState EndingCopy = *Existing;
			ApplyPairedCarryExitLaunch(CurrentState.SyncState, EndingCopy);
		}
	}
	else if (StepResult.bForceClearPairedMovement)
	{
		if (FPairedMovementSyncState* Existing = CurrentState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
			Existing && Existing->SessionId != 0)
		{
			const uint64 EndedId = Existing->SessionId;
			Existing->Clear();
			Existing->LastEndedSessionId = EndedId;
		}
	}
}

void URollbackInteractionSimulation::OnPreSimulationTick(FChaosMoverPreSimContext& Context)
{
	FrameStepResult = FRollbackCombatantStepResult();
	bHasFrameStepResult = ResolveStepResult(Context.TimeStep, FrameStepResult);

	if (bHasFrameStepResult)
	{
		CurrentState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FRollbackInteractionSyncState>() = FrameStepResult.NextState;
		ApplyPairedCarryBridge(Context.TimeStep, FrameStepResult);
	}

	const FRollbackInteractionLocalSimInput* LocalInput = GetLocalSimInput().FindDataByType<FRollbackInteractionLocalSimInput>();
	const FRollbackInteractionActionRule* ActiveRule = (bHasFrameStepResult && LocalInput && LocalInput->ActionRules.IsValidIndex(FrameStepResult.NextState.ActionSlot))
		? &LocalInput->ActionRules[FrameStepResult.NextState.ActionSlot]
		: nullptr;

	if (bHasFrameStepResult && FrameStepResult.NextState.IsThrowMovementLocked(ActiveRule))
	{
		Context.InputData = MakeLockedThrowInputs(Context.InputData);
		Super::OnPreSimulationTick(Context);
		if (CurrentState.SyncState.MovementMode != UChaosRollbackThrowMode::ModeName
			&& HasMovementMode(UChaosRollbackThrowMode::ModeName))
		{
			QueueNextMovementMode(UChaosRollbackThrowMode::ModeName);
		}
	}
	else
	{
		Super::OnPreSimulationTick(Context);
		if (CurrentState.SyncState.MovementMode == UChaosRollbackThrowMode::ModeName)
		{
			QueueNextMovementMode(DefaultModeNames::Falling);
		}
	}
}

void URollbackInteractionSimulation::OnSimulationTick(
	const FMoverSimContext& SimContext,
	const FMoverTimeStep& TimeStep,
	const FMoverTickStartData& StartData,
	FMoverTickEndData& EndData)
{
	const FRollbackInteractionLocalSimInput* LocalInput = GetLocalSimInput().FindDataByType<FRollbackInteractionLocalSimInput>();
	const FRollbackInteractionActionRule* ActiveRule = (bHasFrameStepResult && LocalInput && LocalInput->ActionRules.IsValidIndex(FrameStepResult.NextState.ActionSlot))
		? &LocalInput->ActionRules[FrameStepResult.NextState.ActionSlot]
		: nullptr;

	if (bHasFrameStepResult && FrameStepResult.NextState.IsThrowMovementLocked(ActiveRule))
	{
		CurrentState.InputCmd.InputCollection = MakeLockedThrowInputs(CurrentState.InputCmd.InputCollection);
	}

	Super::OnSimulationTick(SimContext, TimeStep, StartData, EndData);
}

void URollbackInteractionSimulation::DoSimulationTick(const FMoverTimeStep& TimeStep, FMoverTickStartData& StartData, FMoverTickEndData& EndData)
{
	Super::DoSimulationTick(TimeStep, StartData, EndData);

	if (TimeStep.ServerFrame < 0)
	{
		return;
	}

	// 将本物理步结束后的自身不可变快照（含本帧消费的输入与最新同步状态）写入环形缓冲，供下一帧全员确定性裁决。
	FRollbackCombatantSnapshot EndSnap = BuildSnapshotFromCurrentState(TimeStep.ServerFrame, EndData.SyncState, CurrentState.InputCmd);
	if (EndSnap.CombatantId != 0)
	{
		CachedCombatantId = EndSnap.CombatantId;
		RecordCombatantSnapshot(EndSnap);
	}
}

void URollbackInteractionSimulation::OnPostSimulationTick(FChaosMoverPostSimContext& Context)
{
	if (bHasFrameStepResult)
	{
		Context.SyncStateData.FindOrAddMutableDataByType<FRollbackInteractionSyncState>() = FrameStepResult.NextState;
	}

	Super::OnPostSimulationTick(Context);
}

void URollbackInteractionSimulation::OnModifyContacts(
	const FMoverTimeStep& TimeStep,
	const UE::ChaosMover::FSimulationInputData& InputData,
	const UE::ChaosMover::FSimulationOutputData& OutputData,
	Chaos::FCollisionContactModifier& Modifier)
{
	// 先执行基类 PairedMovement 搭档防互撞（涵盖活跃配对与退出宽限窗）。
	Super::OnModifyContacts(TimeStep, InputData, OutputData, Modifier);

	if (!bHasFrameStepResult || !Solver || FrameStepResult.NextState.bIsFollower)
	{
		return;
	}

	const ERollbackInteractionPhase Phase = FrameStepResult.NextState.Phase;
	if (Phase != ERollbackInteractionPhase::Holding && Phase != ERollbackInteractionPhase::Throwing)
	{
		return;
	}

	const uint32 PartnerId = FrameStepResult.NextState.PartnerCombatantId;
	if (PartnerId == 0)
	{
		return;
	}

	Chaos::FPBDRigidParticleHandle* SelfParticle = GetControlledParticle();
	if (!SelfParticle)
	{
		return;
	}

	Chaos::FPBDRigidParticleHandle* PartnerParticle = nullptr;
	{
		FScopeLock Lock(&GRollbackSimulationsLock);
		if (const FRollbackSolverRegistryEntry* Entry = GRollbackSolvers.Find(Solver))
		{
			for (const URollbackInteractionSimulation* OtherSim : Entry->Simulations)
			{
				if (OtherSim && OtherSim != this && OtherSim->CachedCombatantId == PartnerId)
				{
					PartnerParticle = OtherSim->GetControlledParticle();
					break;
				}
			}
		}
	}

	if (!PartnerParticle)
	{
		return;
	}

	for (Chaos::FContactPairModifier& Contact : Modifier.GetContacts(SelfParticle))
	{
		const auto Particles = Contact.GetParticlePair();
		if (Particles[0] == PartnerParticle || Particles[1] == PartnerParticle)
		{
			Contact.Disable();
		}
	}
}
