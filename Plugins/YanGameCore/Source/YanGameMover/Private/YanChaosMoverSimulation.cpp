#include "YanChaosMoverSimulation.h"

#include "Chaos/ContactModification.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "Chaos/ShapeInstance.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/Character/ChaosCharacterInputs.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionWarpingTypes.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "Engine/EngineTypes.h"
#include "Framework/Threading.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"
#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanBlinkToMove.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/DoubleJump/YanJumpPulseState.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "MoverMode/Grappling/YanGrappleState.h"
#include "MoverMode/WorldTrigger/ChaosCharacterLaunchPadCheck.h"
#include "MoverMode/WorldTrigger/ChaosCharacterTeleporterCheck.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "MovementMode.h"
#include "MoverTypes.h"
#include "Security/YanMoverAbilityAuth.h"
#include "WorldTrigger/WorldTriggerInputs.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanChaosMoverSimulation)

namespace YanMoverCVars
{
	static bool bBlockPawnPushImpulse = true;
	static FAutoConsoleVariableRef CVarBlockPawnPushImpulse(
		TEXT("p.YanMover.Pawn.BlockPushImpulse"),
		bBlockPawnPushImpulse,
		TEXT("角色相撞时是否把被动一方视作无限质量，使其不被撞开"));

	static float PawnApproachSpeedThreshold = 10.0f;
	static FAutoConsoleVariableRef CVarPawnApproachSpeedThreshold(
		TEXT("p.YanMover.Pawn.ApproachSpeedThreshold"),
		PawnApproachSpeedThreshold,
		TEXT("判定角色正朝对方接近的水平速度阈值（cm/s）"));
}

namespace
{
	FCriticalSection WallDragSimulationsLock;
	TMap<Chaos::FPhysicsSolver*, TArray<UYanChaosMoverSimulation*>> WallDragSolverSimulations;

	bool CanEndControlDuringScene(const UScriptStruct* EffectType)
	{
		return EffectType == FClinchEndEffect::StaticStruct()
			|| EffectType == FWallGrindEndEffect::StaticStruct()
			|| EffectType == FWallDragCarryControlEffect::StaticStruct()
			|| EffectType == FWallDragPairContactEffect::StaticStruct();
	}

	FMoverDataCollection GetSceneInputs(const FMoverDataCollection& RawInputCollection, const FMoverDataCollection& TrustedLocal, const bool bRemoteInput)
	{
		FMoverDataCollection Filtered;
		Filtered.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
		const FMoverDataCollection& Local = bRemoteInput ? TrustedLocal : RawInputCollection;
		if (const auto* Warping = Local.FindDataByType<FMoverMotionWarpingInputs>())
		{
			Filtered.AddDataByCopy(Warping);
		}
		if (bRemoteInput)
		{
			return Filtered;
		}
		if (const auto* Prediction = Local.FindDataByType<FContextualScenePrediction>())
		{
			Filtered.AddDataByCopy(Prediction);
		}
		if (const auto* Effects = Local.FindDataByType<FChaosNetInstantMovementEffectsQueue>())
		{
			Filtered.AddDataByCopy(Effects);
			auto* SceneEffects = Filtered.FindMutableDataByType<FChaosNetInstantMovementEffectsQueue>();
			SceneEffects->Effects.RemoveAll([](const FChaosNetInstantMovementEffect& Entry)
			{
				return Entry.Effect.GetScriptStruct() != FContextualSceneAlignmentEffect::StaticStruct()
					&& !CanEndControlDuringScene(Entry.Effect.GetScriptStruct());
			});
		}
		return Filtered;
	}

	bool HasPendingSceneAlignmentEffect(const FMoverDataCollection* Collection)
	{
		if (!Collection)
		{
			return false;
		}
		if (const auto* Effects = Collection->FindDataByType<FChaosNetInstantMovementEffectsQueue>())
		{
			return Effects->Effects.ContainsByPredicate([](const FChaosNetInstantMovementEffect& Entry)
			{
				const auto* Alignment = Entry.Effect.GetPtr<FContextualSceneAlignmentEffect>();
				return Alignment && Alignment->DurationMs > 0.f;
			});
		}
		return false;
	}

	bool IsRemoteServerInput(const FMoverDataCollection& LocalInputs)
	{
		const auto* SimInputs = LocalInputs.FindDataByType<FChaosMoverSimulationDefaultInputs>();
		const auto* Network = SimInputs ? SimInputs->AsyncNetworkPhysicsComponent : nullptr;
		return Network && Network->IsServer() && !Network->IsLocallyControlled();
	}

	FMoverDataCollection GetServerIntentInputs(const FMoverDataCollection& RawInputCollection, const FMoverDataCollection& TrustedLocal, const bool bRemoteInput)
	{
		FMoverDataCollection Filtered;
		if (!bRemoteInput)
		{
			// 数据集合的拷贝构造共享条目；通过赋值深拷贝，过滤不得改写原始输入或回滚历史。
			Filtered = RawInputCollection;
			return Filtered;
		}

		UYanChaosMoverSimulation::BuildServerInputCollection(RawInputCollection, TrustedLocal, Filtered);
		return Filtered;
	}

	FMoverDataCollection GetSanitizedServerInputs(
		const FMoverTimeStep& TimeStep,
		const FMoverDataCollection& RawInputCollection,
		const FMoverDataCollection& TrustedLocal,
		FYanMoverAbilityAuth* Auth,
		const bool bRemoteInput,
		const bool bSceneFiltered = false)
	{
		FMoverDataCollection Filtered = GetServerIntentInputs(RawInputCollection, TrustedLocal, bRemoteInput);
		if (Auth)
		{
			const auto* CharacterInputs = Filtered.FindDataByType<FCharacterDefaultInputs>();
			auto& YanInputs = Filtered.FindOrAddMutableDataByType<FYanCharacterInputs>();
			Auth->SanitizeServerInputs(TimeStep.ServerFrame, YanInputs, FPlatformTime::Seconds(), TimeStep.bIsResimulating,
				CharacterInputs, bRemoteInput, !bSceneFiltered);
			if (!bSceneFiltered)
			{
				Auth->ApplyServerGrappleInput(TimeStep.ServerFrame, TimeStep.bIsResimulating, YanInputs);
			}
		}
		else
		{
			Filtered.RemoveDataByType(FYanCharacterInputs::StaticStruct());
		}
		return Filtered;
	}
}

void UYanChaosMoverSimulation::BuildServerInputCollection(const FMoverDataCollection& Remote, const FMoverDataCollection& TrustedLocal, FMoverDataCollection& OutIntents)
{
	OutIntents.Empty();
	for (const TSharedPtr<FMoverDataStructBase>& Entry : Remote.GetDataArray())
	{
		if (!Entry)
		{
			continue;
		}

		const UScriptStruct* Type = Entry->GetScriptStruct();
		if (Type == FCharacterDefaultInputs::StaticStruct() || Type == FYanCharacterInputs::StaticStruct() || Type == FWorldTriggerInputs::StaticStruct())
		{
			OutIntents.AddDataByCopy(Entry.Get());
		}
	}

	// 建议模式会被 ChaosMover 直接排队，跳过对应 Transition 的进入条件。
	if (auto* Character = OutIntents.FindMutableDataByType<FCharacterDefaultInputs>())
	{
		Character->SuggestedMovementMode = NAME_None;
		Character->bUsingMovementBase = false;
		Character->MovementBase = nullptr;
		Character->MovementBaseBoneName = NAME_None;
		const FVector MoveInput = Character->GetMoveInput();
		const bool bValidDirection = Character->GetMoveInputType() == EMoveInputType::DirectionalIntent
			&& YanMoverSecurity::IsFiniteVector(MoveInput);
		Character->SetMoveInput(EMoveInputType::DirectionalIntent, bValidDirection ? MoveInput.GetClampedToMaxSize(1.0) : FVector::ZeroVector);
		if (!YanMoverSecurity::IsFiniteVector(Character->OrientationIntent))
		{
			Character->OrientationIntent = FVector::ZeroVector;
		}
		if (Character->ControlRotation.ContainsNaN())
		{
			Character->ControlRotation = FRotator::ZeroRotator;
		}
	}

	if (const auto* Launch = TrustedLocal.FindDataByType<FChaosMoverLaunchInputs>())
	{
		OutIntents.AddDataByCopy(Launch);
	}
	if (const auto* Warping = TrustedLocal.FindDataByType<FMoverMotionWarpingInputs>())
	{
		OutIntents.AddDataByCopy(Warping);
	}
}

void UYanChaosMoverSimulation::SetAbilityAuth(TSharedPtr<FYanMoverAbilityAuth> InAuth, const bool bInEnforceAuth)
{
	AbilityAuth         = MoveTemp(InAuth);
	bEnforceAbilityAuth = bInEnforceAuth;
}

FWallDragPairContactState UYanChaosMoverSimulation::ResolveActivePairContactState(const FMoverSyncState& SyncState, const double CurrentSimTimeMs)
{
	if (const FWallDragPairContactState* Explicit = SyncState.SyncStateCollection.FindDataByType<FWallDragPairContactState>();
		Explicit && Explicit->IsValid())
	{
		return *Explicit;
	}

	if (const FWallDragCarrySyncState* Carry = SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
		Carry && Carry->IsActive(CurrentSimTimeMs))
	{
		FWallDragPairContactState Result;
		Result.SessionId = Carry->SessionId;
		Result.bIsAttacker = (Carry->Role == EWallDragCarryRole::Attacker);
		Result.bHasRole = true;
		return Result;
	}

	for (const TSharedPtr<FLayeredMoveBase>& Move : SyncState.LayeredMoves.GetActiveMoves())
	{
		if (Move && Move->GetScriptStruct() == FYanLayeredMove_WallGrind::StaticStruct())
		{
			const FYanLayeredMove_WallGrind& Grind = static_cast<const FYanLayeredMove_WallGrind&>(*Move);
			if (Grind.SessionId != 0 && !Grind.bSessionEnded)
			{
				FWallDragPairContactState Result;
				Result.SessionId = Grind.SessionId;
				Result.bIsAttacker = Grind.bIsAttacker;
				Result.bHasRole = true;
				return Result;
			}
		}
	}

	return FWallDragPairContactState();
}

bool UYanChaosMoverSimulation::ShouldFilterSceneInputs(const FMoverSyncState& State, const FMoverTimeStep& TimeStep,
	const FMoverDataCollection& InputCollection, const bool bRemoteInput, const FMoverDataCollection* LocalInputs)
{
	if (HasPendingSceneAlignmentEffect(LocalInputs))
	{
		return true;
	}

	const auto* Prediction = bRemoteInput ? nullptr : InputCollection.FindDataByType<FContextualScenePrediction>();
	const auto* Scene = State.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
	if (Prediction && Prediction->bAbort && (!Scene || Scene->SceneId == 0))
	{
		return false;
	}

	return FContextualSceneMovementState::IsInSceneMode(State)
		|| FContextualSceneMovementState::IsLocked(State, TimeStep.BaseSimTimeMs)
		|| (Prediction && Prediction->RequestId != 0 && !Prediction->bAbort && (!Scene || Scene->PredictionId != Prediction->RequestId))
		|| (!bRemoteInput && HasPendingSceneAlignmentEffect(&InputCollection));
}

void UYanChaosMoverSimulation::FilterLocalSimInputForScene(FMoverDataCollection& LocalInputs)
{
	if (auto* Effects = LocalInputs.FindMutableDataByType<FChaosNetInstantMovementEffectsQueue>())
	{
		Effects->Effects.RemoveAll([](const FChaosNetInstantMovementEffect& Entry)
		{
			return Entry.Effect.GetScriptStruct() != FContextualSceneAlignmentEffect::StaticStruct()
				&& !CanEndControlDuringScene(Entry.Effect.GetScriptStruct());
		});
	}
	if (auto* Moves = LocalInputs.FindMutableDataByType<FChaosNetLayeredMovesQueue>())
	{
		Moves->Moves.RemoveAll([](const FChaosNetLayeredMove& Entry)
		{
			return !Entry.Move.IsValid() || !Entry.Move.Get().HasGameplayTag(Mover_AnimRootMotion_Montage, false);
		});
	}
	if (auto* MoveInstances = LocalInputs.FindMutableDataByType<FChaosNetLayeredMoveInstancesQueue>())
	{
		MoveInstances->Moves.Reset();
	}
}

void UYanChaosMoverSimulation::ActivateImmediateLayeredMoveForCurrentTick(const TSharedPtr<FLayeredMoveBase>& Move, const FMoverTimeStep& TimeStep)
{
	if (!Move.IsValid())
	{
		return;
	}

	const TSharedPtr<FLayeredMoveBase> ClonedMove(Move->Clone());
	if (!ClonedMove.IsValid())
	{
		return;
	}

	CurrentState.SyncState.LayeredMoves.QueueLayeredMove(ClonedMove);
	CurrentState.SyncState.LayeredMoves.GenerateActiveMoves_Async(TimeStep, Blackboard.Get());
}

void UYanChaosMoverSimulation::OnInit()
{
	Super::OnInit();

	if (Solver)
	{
		FScopeLock Lock(&WallDragSimulationsLock);
		WallDragSolverSimulations.FindOrAdd(Solver).AddUnique(this);
	}

	if (const UYanWorldTriggerSubsystem* TriggerSubsystem = World ? World->GetSubsystem<UYanWorldTriggerSubsystem>() : nullptr)
	{
		WorldTriggerRegistry = TriggerSubsystem->GetRegistry();
	}

	if (UYanMoverSecuritySubsystem* SecuritySubsystem = World ? World->GetSubsystem<UYanMoverSecuritySubsystem>() : nullptr)
	{
		if (AActor* OwnerActor = GetTypedOuter<AActor>())
		{
			AbilityAuth         = SecuritySubsystem->FindOrCreateAuth(OwnerActor);
			bEnforceAbilityAuth = OwnerActor->HasAuthority();
		}
	}
}

void UYanChaosMoverSimulation::OnDeinit()
{
	if (Solver)
	{
		FScopeLock Lock(&WallDragSimulationsLock);
		if (TArray<UYanChaosMoverSimulation*>* SolverList = WallDragSolverSimulations.Find(Solver))
		{
			SolverList->RemoveSwap(this);
			if (SolverList->IsEmpty())
			{
				WallDragSolverSimulations.Remove(Solver);
			}
		}
	}

	WorldTriggerRegistry.Reset();
	AbilityAuth.Reset();
	bEnforceAbilityAuth = false;

	Super::OnDeinit();
}

void UYanChaosMoverSimulation::CollectDisabledPartnerSimulations(const double CurrentSimTimeMs, TArray<const UYanChaosMoverSimulation*, TInlineAllocator<4>>& OutPartners) const
{
	Chaos::EnsureIsInPhysicsThreadContext();

	OutPartners.Reset();
	const FWallDragPairContactState SelfContactState = ResolveActivePairContactState(CurrentState.SyncState, CurrentSimTimeMs);
	if (!SelfContactState.IsValid() || !Solver)
	{
		return;
	}

	FScopeLock Lock(&WallDragSimulationsLock);
	if (const TArray<UYanChaosMoverSimulation*>* SolverList = WallDragSolverSimulations.Find(Solver))
	{
		for (const UYanChaosMoverSimulation* OtherSim : *SolverList)
		{
			if (!OtherSim || OtherSim == this)
			{
				continue;
			}
			const FWallDragPairContactState OtherContactState = ResolveActivePairContactState(OtherSim->CurrentState.SyncState, CurrentSimTimeMs);
			if (FWallDragPairContactState::ShouldDisableContact(SelfContactState, OtherContactState))
			{
				OutPartners.Add(OtherSim);
			}
		}
	}
}

bool UYanChaosMoverSimulation::TryGetCarryAttackerState_PhysicsThread(
	const uint64 SessionId,
	const int32 CurrentServerFrame,
	const double CurrentSimTimeMs,
	FVector& OutLocation,
	FVector& OutVelocity,
	FVector& OutDirection,
	bool& bOutAlreadyTickedThisFrame) const
{
	if (SessionId == 0 || !Solver || CurrentServerFrame == INDEX_NONE)
	{
		return false;
	}

	FScopeLock Lock(&WallDragSimulationsLock);
	const TArray<UYanChaosMoverSimulation*>* SolverList = WallDragSolverSimulations.Find(Solver);
	if (!SolverList)
	{
		return false;
	}

	const int32 CurrentSlot = CurrentServerFrame & (CarryAttackerHistoryCapacity - 1);
	const int32 PrevFrame = CurrentServerFrame - 1;
	const int32 PrevSlot = PrevFrame & (CarryAttackerHistoryCapacity - 1);

	for (const UYanChaosMoverSimulation* OtherSim : *SolverList)
	{
		if (!OtherSim || OtherSim == this)
		{
			continue;
		}

		// 1. 优先命中当前 ServerFrame 的精确帧末快照（攻方本帧已先完成 Tick）。
		const FCarryAttackerFrameSnapshot& CurSnap = OtherSim->CarryAttackerHistory[CurrentSlot];
		if (CurSnap.SessionId == SessionId && CurSnap.ServerFrame == CurrentServerFrame)
		{
			OutLocation = CurSnap.Location;
			OutVelocity = CurSnap.Velocity;
			OutDirection = CurSnap.Direction;
			bOutAlreadyTickedThisFrame = true;
			return true;
		}

		// 2. 若攻方本帧尚未 Tick，严格命中 CurrentServerFrame - 1 的上一帧精确末态（绝不读取未校验帧号的 CurrentState，防止回滚重演误读未来帧）。
		if (PrevFrame >= 0)
		{
			const FCarryAttackerFrameSnapshot& PrevSnap = OtherSim->CarryAttackerHistory[PrevSlot];
			if (PrevSnap.SessionId == SessionId && PrevSnap.ServerFrame == PrevFrame)
			{
				OutLocation = PrevSnap.Location;
				OutVelocity = PrevSnap.Velocity;
				OutDirection = PrevSnap.Direction;
				bOutAlreadyTickedThisFrame = false;
				return true;
			}
		}
	}

	return false;
}

void UYanChaosMoverSimulation::DoSimulationTick(const FMoverTimeStep& TimeStep, FMoverTickStartData& StartData, FMoverTickEndData& EndData)
{
	StepRawInputs = StartData.InputCmd.InputCollection;
	ActiveStepEndData = &EndData;
	Super::DoSimulationTick(TimeStep, StartData, EndData);
	ActiveStepEndData = nullptr;
	StepRawInputs.Empty();

	if (TimeStep.ServerFrame != INDEX_NONE)
	{
		const int32 Slot = TimeStep.ServerFrame & (CarryAttackerHistoryCapacity - 1);
		if (const FWallDragCarrySyncState* EndCarry = EndData.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
		    EndCarry && EndCarry->Role == EWallDragCarryRole::Attacker && EndCarry->IsActive(TimeStep.BaseSimTimeMs))
		{
			if (const FMoverDefaultSyncState* EndDefault = EndData.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
			{
				FCarryAttackerFrameSnapshot& Snap = CarryAttackerHistory[Slot];
				Snap.SessionId = EndCarry->SessionId;
				Snap.ServerFrame = TimeStep.ServerFrame;
				Snap.Location = EndDefault->GetLocation_WorldSpace();
				Snap.Velocity = EndDefault->GetVelocity_WorldSpace();
				Snap.Direction = EndCarry->CurrentDirection;
				return;
			}
		}

		// 若该帧不再处于攻方 Carry 状态，清空对应槽位，避免重演时命中陈旧快照。
		if (CarryAttackerHistory[Slot].ServerFrame == TimeStep.ServerFrame)
		{
			CarryAttackerHistory[Slot].SessionId = 0;
			CarryAttackerHistory[Slot].ServerFrame = INDEX_NONE;
		}
	}
}

void UYanChaosMoverSimulation::OnPreSimulationTick(FChaosMoverPreSimContext& Context)
{
	StepRawInputs = Context.InputData;
	const FMoverDataCollection& ConstLocalInput = GetLocalSimInput();
	const bool bRemoteInput = IsRemoteServerInput(ConstLocalInput);
	if (bSceneAlignmentQueued || ShouldFilterSceneInputs(CurrentState.SyncState, Context.TimeStep, StepRawInputs, bRemoteInput, &ConstLocalInput))
	{
		StateMachine.ClearQueuedMode();
		Context.InputData = GetSceneInputs(StepRawInputs, ConstLocalInput, bRemoteInput);
		Super::OnPreSimulationTick(Context);
		return;
	}

	if (bRemoteInput)
	{
		// 基类会读取建议模式及设置覆盖，但此阶段不推进技能授权账本。
		Context.InputData = GetServerIntentInputs(StepRawInputs, ConstLocalInput, true);
		Super::OnPreSimulationTick(Context);
		return;
	}

	Super::OnPreSimulationTick(Context);
}

void UYanChaosMoverSimulation::OnSimulationTick(const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep,
	const FMoverTickStartData& StartData, FMoverTickEndData& EndData)
{
	// 基类 PrepareStartData 已读取实际物理位置，此处记录入门后再运行 Transition。
	if (WorldTriggerRegistry)
	{
		FMoverDataCollection& SyncStateCollection = CurrentState.SyncState.SyncStateCollection;
		if (const auto* DefaultSyncState = SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			const auto* SimInputs = GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
			const float Radius = SimInputs && SimInputs->PawnCollisionRadius > 0.f ? SimInputs->PawnCollisionRadius : 42.f;
			const float HalfHeight = SimInputs && SimInputs->PawnCollisionHalfHeight > 0.f ? SimInputs->PawnCollisionHalfHeight : 96.f;
			auto* State = SyncStateCollection.FindMutableDataByType<FYanWorldTriggerState>();
			TArray<FPortalEntry> NewEntries;
			WorldTriggerRegistry->UpdatePortalEntries(State ? State->PortalEntries : NewEntries,
				DefaultSyncState->GetLocation_WorldSpace(), DefaultSyncState->GetVelocity_WorldSpace(),
				Radius, HalfHeight, State ? State->TeleportCount : 0);
			if (!NewEntries.IsEmpty())
			{
				SyncStateCollection.FindOrAddMutableDataByType<FYanWorldTriggerState>().PortalEntries = MoveTemp(NewEntries);
			}
		}
	}

	const FMoverDataCollection& ConstLocalInput = GetLocalSimInput();
	const bool bRemoteInput = IsRemoteServerInput(ConstLocalInput);
	if (bSceneAlignmentQueued || ShouldFilterSceneInputs(CurrentState.SyncState, TimeStep, StepRawInputs, bRemoteInput, &ConstLocalInput))
	{
		StateMachine.ClearQueuedMode();
		if (AbilityAuth && (bRemoteInput || bEnforceAbilityAuth))
		{
			// 场景锁拒绝本帧输入以及尚待授权的脉冲，不把它们带到解锁后。
			GetSanitizedServerInputs(TimeStep, StepRawInputs, ConstLocalInput, AbilityAuth.Get(), bRemoteInput, true);
		}
		if (auto* TriggerState = CurrentState.SyncState.SyncStateCollection.FindMutableDataByType<FYanWorldTriggerState>())
		{
			TriggerState->PendingTeleport = {};
		}
		CurrentState.InputCmd.InputCollection = GetSceneInputs(StepRawInputs, ConstLocalInput, bRemoteInput);
		Super::OnSimulationTick(SimContext, TimeStep, StartData, EndData);
		bSceneAlignmentQueued = false;
		return;
	}

	const auto SimulateWithPortalRequest = [&](FMoverDataCollection&& SimInputCollection)
	{
		CurrentState.InputCmd.InputCollection = MoveTemp(SimInputCollection);
		const auto* WorldInputs = CurrentState.InputCmd.InputCollection.FindDataByType<FWorldTriggerInputs>();
		UChaosCharacterTeleporterCheck::UpdatePendingRequest(*this, TimeStep, WorldInputs, CurrentState.SyncState);
		Super::OnSimulationTick(SimContext, TimeStep, StartData, EndData);
	};
	if (bRemoteInput || bEnforceAbilityAuth)
	{
		SimulateWithPortalRequest(GetSanitizedServerInputs(TimeStep, StepRawInputs, ConstLocalInput, AbilityAuth.Get(), bRemoteInput));
		return;
	}

	FMoverDataCollection UnfilteredCopy;
	UnfilteredCopy = StepRawInputs;
	SimulateWithPortalRequest(MoveTemp(UnfilteredCopy));
}

void UYanChaosMoverSimulation::ApplyAction_Internal(const TInstancedStruct<FNetworkPhysicsActionPayload>& ActionInstance)
{
	if (const auto* EffectAction = ActionInstance.GetPtr<FChaosMoverInstantMovementEffectAction>())
	{
		if (const auto* SceneEffect = EffectAction->Effect.GetPtr<FContextualSceneAlignmentEffect>())
		{
			bSceneAlignmentQueued |= SceneEffect->DurationMs > 0.f;
			Super::ApplyAction_Internal(ActionInstance);
			return;
		}
		if (!CanEndControlDuringScene(EffectAction->Effect.GetScriptStruct())
		    && (bSceneAlignmentQueued || FContextualSceneMovementState::IsInSceneMode(CurrentState.SyncState)))
		{
			return;
		}
	}
	if (bSceneAlignmentQueued || FContextualSceneMovementState::IsInSceneMode(CurrentState.SyncState))
	{
		if (const auto* MoveAction = ActionInstance.GetPtr<FChaosMoverLayeredMoveAction>();
			MoveAction && (!MoveAction->Move.IsValid() || !MoveAction->Move.Get().HasGameplayTag(Mover_AnimRootMotion_Montage, false)))
		{
			return;
		}
		if (ActionInstance.GetPtr<FChaosMoverLayeredMoveInstanceAction>())
		{
			return;
		}
	}
	Super::ApplyAction_Internal(ActionInstance);
}

void UYanChaosMoverSimulation::OnPostSimulationTick(FChaosMoverPostSimContext& Context)
{
	const FMoverTimeStep& TimeStep = Context.TimeStep;
	FMoverDataCollection& SyncStateCollection = Context.SyncStateData;
	const FMoverSyncState* EndSyncState = GetActiveStepEndSyncState();
	const FName EndModeName = EndSyncState ? EndSyncState->MovementMode : StateMachine.GetCurrentModeName();

	if (FYanFatigueState* FatigueState = SyncStateCollection.FindMutableDataByType<FYanFatigueState>())
	{
		// 以本步结束时所处模式是否带地面标签判定落地，滑铲等自定义地面模式同样生效
		const TWeakObjectPtr<const UBaseMovementMode> EndMode = FindMovementModeByName(EndModeName);
		const bool bOnGround = EndMode.IsValid() && EndMode->HasGameplayTag(Mover_IsOnGround, true);

		FatigueState->Recover(TimeStep.StepMs * 0.001f, bOnGround);
		if (FatigueState->IsEmpty())
		{
			// 全部恢复后整个条目出集合，不再随每帧状态复制
			SyncStateCollection.RemoveDataByType(FYanFatigueState::StaticStruct());
		}
	}

	if (FYanWorldTriggerState* TriggerState = SyncStateCollection.FindMutableDataByType<FYanWorldTriggerState>();
		WorldTriggerRegistry && TriggerState)
	{
		if (const auto* DefaultSyncState = SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
		{
			const auto* SimInputs = GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
			UChaosCharacterLaunchPadCheck::UpdateLaunchResidencies(*TriggerState, *DefaultSyncState, SimInputs, *WorldTriggerRegistry);
		}
	}

	// 供空中读跳跃脉冲的 Transition 识别上升沿，见 FYanJumpPulseState
	const FCharacterDefaultInputs* CharacterInputs = CurrentState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	if (CharacterInputs && CharacterInputs->bIsJumpJustPressed)
	{
		SyncStateCollection.FindOrAddMutableDataByType<FYanJumpPulseState>();
	}
	else
	{
		SyncStateCollection.RemoveDataByType(FYanJumpPulseState::StaticStruct());
	}

	// 供挣脱判定识别按键上升沿并维护钩锁会话寿命/锚点锁定
	const FYanCharacterInputs* YanInputs = CurrentState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	if (YanInputs && YanInputs->bWantsToBreakFree)
	{
		SyncStateCollection.FindOrAddMutableDataByType<FYanBreakFreePulseState>();
	}
	else
	{
		SyncStateCollection.RemoveDataByType(FYanBreakFreePulseState::StaticStruct());
	}

	if (YanInputs && YanInputs->bIsGrapplingActive)
	{
		if (EndModeName == TEXT("Grappling") && SyncStateCollection.FindDataByType<FYanGrappleState>() == nullptr)
		{
			FYanGrappleState& GrappleState     = SyncStateCollection.FindOrAddMutableDataByType<FYanGrappleState>();
			GrappleState.GrappleStartSimTimeMs = TimeStep.BaseSimTimeMs;
			GrappleState.InitialAnchorPoint    = YanInputs->GrappleAnchorPoint;
			GrappleState.InitialHookLocation   = YanInputs->GrappleHookLocation;
			GrappleState.bHookedDynamicTarget  = false;
			if (const FChaosMoverSimulationDefaultInputs* SimInputs = GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>())
			{
				GrappleState.bHookedDynamicTarget = YanMoverSecurity::HasBlockingObjectNear_PhysicsThread(
					*SimInputs, YanInputs->GrappleHookLocation, /*Radius=*/350.0f, ECC_Pawn);
			}
		}
	}
	else if (SyncStateCollection.FindDataByType<FYanGrappleState>() != nullptr)
	{
		SyncStateCollection.RemoveDataByType(FYanGrappleState::StaticStruct());
		// 钩锁会话结束时写入仿真层重入底线冷却，阻断 60Hz 翻转 bIsGrapplingActive 续杯
		SyncStateCollection.FindOrAddMutableDataByType<FYanFatigueState>().Accumulate(
			MoverFatigueTags::Grapple, /*Cost=*/1.0f, /*RecoveryPerSecond=*/2.5f, /*bRecoverAfterLanding=*/false);
	}

	// 只在仍有效的分层移动跨过其仿真结束时间时报告，不用技能激活或请求消费的时间。
	if (EndSyncState)
	{
		EndSyncState->LayeredMoves.ForEachActiveMoveOfType<FYanLayeredMove_BlinkTo>([&](const FYanLayeredMove_BlinkTo& Move)
		{
			if (Move.BlinkRequestId > 0 && Move.DurationMs > 0.f && !Move.IsFinished(TimeStep.BaseSimTimeMs)
				&& Move.IsFinished(TimeStep.BaseSimTimeMs + TimeStep.StepMs))
			{
				AddEvent(MakeShared<FMovementRequestResult>(TimeStep, Move.BlinkRequestId));
			}
		});
	}

	Super::OnPostSimulationTick(Context);
}

void UYanChaosMoverSimulation::OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier)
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

	// 同会话攻守双方禁用彼此胶囊接触，保留双方与世界墙体/地面的真实碰撞
	TArray<const UYanChaosMoverSimulation*, TInlineAllocator<4>> DisabledPartners;
	CollectDisabledPartnerSimulations(TimeStep.BaseSimTimeMs, DisabledPartners);
	if (!DisabledPartners.IsEmpty())
	{
		TArray<const Chaos::FGeometryParticleHandle*, TInlineAllocator<4>> DisabledPartnerParticles;
		for (const UYanChaosMoverSimulation* OtherSim : DisabledPartners)
		{
			if (const Chaos::FPBDRigidParticleHandle* OtherParticle = OtherSim ? OtherSim->GetControlledParticle() : nullptr)
			{
				DisabledPartnerParticles.Add(OtherParticle);
			}
		}

		if (!DisabledPartnerParticles.IsEmpty())
		{
			for (Chaos::FContactPairModifier& PairModifier : Modifier.GetContacts(SelfParticle))
			{
				const auto ParticlePair = PairModifier.GetParticlePair();
				const Chaos::FGeometryParticleHandle* OtherParticle = (ParticlePair[0] == SelfParticle) ? ParticlePair[1] : ParticlePair[0];
				if (DisabledPartnerParticles.Contains(OtherParticle))
				{
					PairModifier.Disable();
				}
			}
		}
	}

	if (!YanMoverCVars::bBlockPawnPushImpulse)
	{
		return;
	}

	for (Chaos::FContactPairModifier& PairModifier : Modifier.GetContacts(SelfParticle))
	{
		const int32 SelfIdx  = (SelfParticle == PairModifier.GetParticlePair()[0]) ? 0 : 1;
		const int32 OtherIdx = 1 - SelfIdx;

		// 只处理角色之间的接触，其余物件仍按原生物理交换冲量
		const Chaos::FShapeInstance* OtherShape = PairModifier.GetShape(OtherIdx);
		if (!OtherShape)
		{
			continue;
		}

		const Chaos::Filter::FCombinedShapeFilterData& CombinedShapeFilter = OtherShape->GetCombinedShapeFilterData();
		const Chaos::Filter::FShapeFilterData&         FilterData          = CombinedShapeFilter.GetShapeFilterData();
		if (FilterData.GetCollisionChannelIndex() != static_cast<uint8>(ECC_Pawn))
		{
			continue;
		}

		// 朝向与速度均取水平分量：垂直方向保留原生表现，踩踏与坠落砸击不受此规则干预
		FVector ToOther = PairModifier.GetParticlePosition(OtherIdx) - PairModifier.GetParticlePosition(SelfIdx);
		ToOther.Z       = 0.0;
		if (!ToOther.Normalize())
		{
			continue;
		}

		FVector SelfVelocity  = PairModifier.GetParticleVelocity(SelfIdx);
		FVector OtherVelocity = PairModifier.GetParticleVelocity(OtherIdx);
		SelfVelocity.Z        = 0.0;
		OtherVelocity.Z       = 0.0;

		const double SelfApproachSpeed  = FVector::DotProduct(SelfVelocity, ToOther);
		const double OtherApproachSpeed = FVector::DotProduct(OtherVelocity, -ToOther);
		const double Threshold          = YanMoverCVars::PawnApproachSpeedThreshold;

		// 单方接近时该方为主动方，被动方按无限质量参与求解；
		// 双方对冲或均未接近则不干预，交由原生求解，避免任一方被凭空钉住
		int32 PassiveIdx = INDEX_NONE;
		if (SelfApproachSpeed > Threshold && OtherApproachSpeed <= Threshold)
		{
			PassiveIdx = OtherIdx;
		}
		else if (OtherApproachSpeed > Threshold && SelfApproachSpeed <= Threshold)
		{
			PassiveIdx = SelfIdx;
		}

		if (PassiveIdx != INDEX_NONE)
		{
			PairModifier.ModifyInvMassScale(0.0, PassiveIdx);
		}
	}
}
