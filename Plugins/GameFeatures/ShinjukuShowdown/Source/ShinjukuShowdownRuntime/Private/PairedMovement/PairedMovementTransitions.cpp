#include "PairedMovement/PairedMovementModes.h"

#include "ChaosMover/ChaosCompositeMovementMode.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Character/Settings/SharedChaosCharacterMovementSettings.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "PairedMovement/PairedMovementSimulation.h"
#include "PairedMovementWallProbeInternal.h"

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementTransitions, Log, All);

UChaosPairedMovementEnterCheck::UChaosPairedMovementEnterCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FName UChaosPairedMovementEnterCheck::ResolveTargetModeName(
	const FPairedMovementSyncState& PairedState,
	const FName CurrentModeName,
	const bool bIsGrounded)
{
	const FName GroundMode = !PairedState.GroundModeName.IsNone()
		? PairedState.GroundModeName
		: ((PairedState.Role == EPairedMovementRole::Follower) ? UChaosPairedFollowMode::ModeName : UChaosPairedMoveGroundMode::ModeName);
	const FName AirMode = !PairedState.AirModeName.IsNone()
		? PairedState.AirModeName
		: ((PairedState.Role == EPairedMovementRole::Follower) ? UChaosPairedFollowMode::ModeName : UChaosPairedMoveAirMode::ModeName);
	const FName WallMode = !PairedState.WallModeName.IsNone()
		? PairedState.WallModeName
		: ((PairedState.Role == EPairedMovementRole::Follower) ? UChaosPairedFollowMode::ModeName : UChaosPairedMoveWallMode::ModeName);

	if (CurrentModeName == GroundMode || CurrentModeName == AirMode || CurrentModeName == WallMode)
	{
		return NAME_None;
	}

	if (PairedState.Role == EPairedMovementRole::Leader && PairedState.IsOnWall())
	{
		return WallMode;
	}

	return bIsGrounded ? GroundMode : AirMode;
}

FTransitionEvalResult UChaosPairedMovementEnterCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep) || PairedState->IsInWallFinish())
	{
		return FTransitionEvalResult::NoTransition;
	}

	bool bIsGrounded = false;
	if (Simulation)
	{
		if (const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin())
		{
			bIsGrounded = CurrentMode->HasGameplayTag(Mover_IsOnGround, true);
		}
		if (!bIsGrounded)
		{
			if (const UMoverBlackboard* Blackboard = Simulation->GetBlackboard())
			{
				FFloorCheckResult FloorResult;
				if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
				{
					bIsGrounded = true;
				}
			}
		}
	}

	const FName TargetMode = ResolveTargetModeName(*PairedState, Params.StartState.SyncState.MovementMode, bIsGrounded);
	if (TargetMode.IsNone())
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (Simulation && !Simulation->HasMovementMode(TargetMode))
	{
		UE_LOGF(LogPairedMovementTransitions, Warning,
			"UChaosPairedMovementEnterCheck target mode '%ls' is not registered on MoverComponent.",
			*TargetMode.ToString());
		return FTransitionEvalResult::NoTransition;
	}

	return FTransitionEvalResult(TargetMode);
}

UChaosPairedGroundToAirCheck::UChaosPairedGroundToAirCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	SharedSettingsClasses.Add(USharedChaosCharacterMovementSettings::StaticClass());
}

void UChaosPairedGroundToAirCheck::OnRegistered()
{
	Super::OnRegistered();
	if (UMoverComponent* MoverComp = GetMoverComponent())
	{
		if (TObjectPtr<const USharedChaosCharacterMovementSettings> SharedSettings = MoverComp->FindSharedSettings<USharedChaosCharacterMovementSettings>())
		{
			SharedSettingsWeakPtr = SharedSettings.Get();
		}
	}
}

bool UChaosPairedGroundToAirCheck::ShouldTransitionToAir(
	const bool bHasWalkableFloor,
	const float FloorDist,
	const float ExpectedFloorDistance,
	const float MaxStepHeight)
{
	if (!bHasWalkableFloor)
	{
		return true;
	}
	return (FloorDist - ExpectedFloorDistance) > MaxStepHeight;
}

FTransitionEvalResult UChaosPairedGroundToAirCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (!Simulation)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep) || PairedState->IsInWallFinish())
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FName AirModeName = !PairedState->AirModeName.IsNone() ? PairedState->AirModeName : UChaosPairedMoveAirMode::ModeName;
	if (AirModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(AirModeName))
	{
		return FTransitionEvalResult::NoTransition;
	}

	UMoverBlackboard* Blackboard = Simulation->GetBlackboard_Mutable();
	if (!Blackboard)
	{
		return FTransitionEvalResult::NoTransition;
	}

	FFloorCheckResult FloorResult;
	const bool bHasFloorEntry = Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult);
	if (!bHasFloorEntry)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
	const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
	const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;

	const TStrongObjectPtr<const USharedChaosCharacterMovementSettings> SharedSettings = SharedSettingsWeakPtr.Pin();
	const float MaxStepHeight = SharedSettings ? SharedSettings->MaxStepHeight : 45.0f;

	const bool bUnsupported = ShouldTransitionToAir(FloorResult.IsWalkableFloor(), FloorResult.FloorDist, ExpectedFloorDist, MaxStepHeight);
	if (!bUnsupported)
	{
		Blackboard->Set(CommonBlackboard::TimeSinceSupported, 0.0f);
		return FTransitionEvalResult::NoTransition;
	}

	float TimeSinceSupported = 0.0f;
	Blackboard->TryGet(CommonBlackboard::TimeSinceSupported, TimeSinceSupported);
	TimeSinceSupported += Params.TimeStep.StepMs * 0.001f;
	Blackboard->Set(CommonBlackboard::TimeSinceSupported, TimeSinceSupported);

	if (TimeSinceSupported >= MaxUnsupportedTimeSeconds)
	{
		return FTransitionEvalResult(AirModeName);
	}

	return FTransitionEvalResult::NoTransition;
}

UChaosPairedAirToGroundCheck::UChaosPairedAirToGroundCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	bFirstSubStepOnly = true;
}

bool UChaosPairedAirToGroundCheck::ShouldTransitionToGround(
	const bool bHasWalkableFloor,
	const float FloorDist,
	const float ExpectedFloorDistance,
	const float DistanceTolerance)
{
	if (!bHasWalkableFloor)
	{
		return false;
	}
	return FloorDist <= (ExpectedFloorDistance + DistanceTolerance + UE_KINDA_SMALL_NUMBER);
}

FTransitionEvalResult UChaosPairedAirToGroundCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (!Simulation)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep) || PairedState->IsInWallFinish())
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FName GroundModeName = !PairedState->GroundModeName.IsNone() ? PairedState->GroundModeName : UChaosPairedMoveGroundMode::ModeName;
	if (GroundModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(GroundModeName))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const UMoverBlackboard* Blackboard = Simulation->GetBlackboard();
	FFloorCheckResult FloorResult;
	if (!Blackboard || !Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
	const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
	const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;

	if (ShouldTransitionToGround(FloorResult.IsWalkableFloor(), FloorResult.FloorDist, ExpectedFloorDist, LandingDistanceTolerance))
	{
		return FTransitionEvalResult(GroundModeName);
	}

	return FTransitionEvalResult::NoTransition;
}

UChaosPairedToWallCheck::UChaosPairedToWallCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	bFirstSubStepOnly = true;
}

bool UChaosPairedToWallCheck::CanStartWallCheck(const FPairedMovementSyncState& PairedState)
{
	return PairedState.Role == EPairedMovementRole::Leader
		&& !PairedState.bLeaderStationary
		&& PairedState.Params.WallParams.bEnableWallDrag
		&& !PairedState.IsOnWall()
		&& PairedState.WallReenterCooldownFrames <= 0;
}

FTransitionEvalResult UChaosPairedToWallCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	using namespace UE::PairedMovement::Private;

	if (!Simulation)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!PairedState || !StartingSyncState || !PairedState->IsActive(Params.TimeStep) || !CanStartWallCheck(*PairedState))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FName WallModeName = !PairedState->WallModeName.IsNone() ? PairedState->WallModeName : UChaosPairedMoveWallMode::ModeName;
	if (WallModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(WallModeName))
	{
		return FTransitionEvalResult::NoTransition;
	}

	FVector HitWallNormal = FVector::ZeroVector;
	if (!ProbeForwardWall_PhysicsThread(
			Simulation,
			StartingSyncState->GetLocation_WorldSpace(),
			PairedState->TravelDirection,
			PairedState->Params.WallParams,
			HitWallNormal))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FCharacterDefaultInputs* CharacterInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
	const FVector ControlFwdWorld = ComputeControlForwardWorld(CharacterInputs);

	EPairedWallState ResolvedWallState = EPairedWallState::None;
	FVector InitialWallDir = FVector::ForwardVector;
	if (!PairedMovementMath::ResolveWallImpact(
			PairedState->TravelDirection,
			HitWallNormal,
			MoveInputWorld,
			ControlFwdWorld,
			PairedState->Params.WallParams,
			ResolvedWallState,
			InitialWallDir))
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (UMoverBlackboard* Blackboard = Simulation->GetBlackboard_Mutable())
	{
		FPendingWallImpact PendingImpact;
		PendingImpact.ServerFrame = Params.TimeStep.ServerFrame;
		PendingImpact.SessionId = PairedState->SessionId;
		PendingImpact.WallState = ResolvedWallState;
		PendingImpact.WallNormal = HitWallNormal;
		PendingImpact.InitialDirection = InitialWallDir;
		Blackboard->Set(WallBlackboardKeys::PendingWallImpact, PendingImpact);
	}

	return FTransitionEvalResult(WallModeName);
}

void UChaosPairedToWallCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	using namespace UE::PairedMovement::Private;

	Super::Trigger_Implementation(Params);

	if (!Simulation)
	{
		return;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const UMoverBlackboard* Blackboard = Simulation->GetBlackboard();
	if (!PairedState || !Blackboard)
	{
		return;
	}

	FPendingWallImpact PendingImpact;
	if (!Blackboard->TryGet(WallBlackboardKeys::PendingWallImpact, PendingImpact)
		|| PendingImpact.SessionId != PairedState->SessionId
		|| PendingImpact.WallState == EPairedWallState::None)
	{
		return;
	}

	TSharedPtr<FPairedMovementWallStateEffect> WallEffect = MakeShared<FPairedMovementWallStateEffect>();
	WallEffect->SessionId = PairedState->SessionId;
	WallEffect->NewWallState = PendingImpact.WallState;
	WallEffect->WallNormal = PendingImpact.WallNormal;
	WallEffect->TravelDirection = PendingImpact.InitialDirection;
	WallEffect->WallReenterCooldownFrames = 0;
	Simulation->QueueInstantMovementEffect_Internal(WallEffect, /*bShouldRollBack=*/true);

	UE_LOGF(LogPairedMovementTransitions, Log,
		"UChaosPairedToWallCheck triggered. Frame=%d SessionId=%llu WallState=%u Normal=(%.2f,%.2f,%.2f) Dir=(%.2f,%.2f,%.2f)",
		Params.TimeStep.ServerFrame,
		PairedState->SessionId,
		static_cast<uint32>(PendingImpact.WallState),
		PendingImpact.WallNormal.X, PendingImpact.WallNormal.Y, PendingImpact.WallNormal.Z,
		PendingImpact.InitialDirection.X, PendingImpact.InitialDirection.Y, PendingImpact.InitialDirection.Z);
}

UChaosPairedWallToFreeCheck::UChaosPairedWallToFreeCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	bFirstSubStepOnly = true;
}

bool UChaosPairedWallToFreeCheck::ShouldLeaveWall(
	const bool bHasWallContact,
	const bool bBlockedBySharpCorner,
	const int32 CurrentLoseContactFrames,
	const int32 GraceFrames)
{
	if (bBlockedBySharpCorner)
	{
		return true;
	}
	if (bHasWallContact)
	{
		return false;
	}
	const int32 SafeGraceFrames = FMath::Max(1, GraceFrames);
	return (CurrentLoseContactFrames + 1) >= SafeGraceFrames;
}

FTransitionEvalResult UChaosPairedWallToFreeCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	using namespace UE::PairedMovement::Private;

	if (!Simulation)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep) || PairedState->IsInWallFinish())
	{
		return FTransitionEvalResult::NoTransition;
	}

	bool bShouldLeave = !PairedState->IsOnWall();
	if (!bShouldLeave)
	{
		const UMoverBlackboard* Blackboard = Simulation->GetBlackboard();
		FWallProbeResult WallProbe;
		if (Blackboard
			&& Blackboard->TryGet(WallBlackboardKeys::LastWallProbe, WallProbe)
			&& WallProbe.SessionId == PairedState->SessionId
			&& WallProbe.ServerFrame == Params.TimeStep.ServerFrame)
		{
			bShouldLeave = ShouldLeaveWall(
				WallProbe.bHasWallContact,
				WallProbe.bBlockedBySharpCorner,
				PairedState->WallLoseContactFrames,
				PairedState->Params.WallParams.WallLoseContactGraceFrames);
		}
	}

	if (!bShouldLeave)
	{
		return FTransitionEvalResult::NoTransition;
	}

	bool bHasWalkableFloor = false;
	if (const UMoverBlackboard* Blackboard = Simulation->GetBlackboard())
	{
		FFloorCheckResult FloorResult;
		if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
		{
			const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
			const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
			const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;
			bHasWalkableFloor = UChaosPairedAirToGroundCheck::ShouldTransitionToGround(true, FloorResult.FloorDist, ExpectedFloorDist, LandingDistanceTolerance);
		}
	}

	if (PairedState->Params.WallParams.bEndSessionOnWallExit)
	{
		const FName ExitModeName = UChaosPairedMovementExitCheck::ResolveExitModeName(PairedState, bHasWalkableFloor);
		if (ExitModeName.IsNone() || ExitModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(ExitModeName))
		{
			return FTransitionEvalResult::NoTransition;
		}
		return FTransitionEvalResult(ExitModeName);
	}

	const FName GroundModeName = !PairedState->GroundModeName.IsNone() ? PairedState->GroundModeName : UChaosPairedMoveGroundMode::ModeName;
	const FName AirModeName = !PairedState->AirModeName.IsNone() ? PairedState->AirModeName : UChaosPairedMoveAirMode::ModeName;
	const FName TargetModeName = bHasWalkableFloor ? GroundModeName : AirModeName;
	if (TargetModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(TargetModeName))
	{
		return FTransitionEvalResult::NoTransition;
	}

	return FTransitionEvalResult(TargetModeName);
}

void UChaosPairedWallToFreeCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	Super::Trigger_Implementation(Params);

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!Simulation || !PairedState || PairedState->SessionId == 0)
	{
		return;
	}

	if (PairedState->Params.WallParams.bEndSessionOnWallExit)
	{
		TSharedPtr<FPairedMovementControlEffect> EndWallSessionEffect = MakeShared<FPairedMovementControlEffect>();
		EndWallSessionEffect->SessionId = PairedState->SessionId;
		EndWallSessionEffect->bEndSession = true;
		Simulation->QueueInstantMovementEffect_Internal(EndWallSessionEffect, /*bShouldRollBack=*/true);

		UE_LOGF(LogPairedMovementTransitions, Log,
			"UChaosPairedWallToFreeCheck ending paired session on wall exit. Frame=%d SessionId=%llu WallState=%u Speed=%.1f Dir=(%.2f,%.2f,%.2f)",
			Params.TimeStep.ServerFrame,
			PairedState->SessionId,
			static_cast<uint32>(PairedState->WallState),
			PairedState->CurrentSpeed,
			PairedState->TravelDirection.X, PairedState->TravelDirection.Y, PairedState->TravelDirection.Z);
		return;
	}

	FVector ResumeHorizDir = PairedState->TravelDirection.GetSafeNormal2D();
	if (ResumeHorizDir.IsNearlyZero())
	{
		ResumeHorizDir = FVector::ForwardVector;
	}

	TSharedPtr<FPairedMovementWallStateEffect> ClearWallEffect = MakeShared<FPairedMovementWallStateEffect>();
	ClearWallEffect->SessionId = PairedState->SessionId;
	ClearWallEffect->NewWallState = EPairedWallState::None;
	ClearWallEffect->WallNormal = FVector::ZeroVector;
	ClearWallEffect->TravelDirection = ResumeHorizDir;
	ClearWallEffect->WallReenterCooldownFrames = PairedState->Params.WallParams.WallReenterCooldownFrames;
	Simulation->QueueInstantMovementEffect_Internal(ClearWallEffect, /*bShouldRollBack=*/true);

	UE_LOGF(LogPairedMovementTransitions, Log,
		"UChaosPairedWallToFreeCheck triggered. Frame=%d SessionId=%llu ResumeDir=(%.2f,%.2f) Cooldown=%d",
		Params.TimeStep.ServerFrame,
		PairedState->SessionId,
		ResumeHorizDir.X, ResumeHorizDir.Y,
		ClearWallEffect->WallReenterCooldownFrames);
}

UChaosPairedMovementExitCheck::UChaosPairedMovementExitCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FName UChaosPairedMovementExitCheck::ResolveExitModeName(const FPairedMovementSyncState* PairedState, const bool bHasWalkableFloor)
{
	if (PairedState && !PairedState->ExitModeName.IsNone())
	{
		return PairedState->ExitModeName;
	}
	// 跟随方（B）触发飞出时必须进入 Falling，避免在平地释放首帧落入 Walking 被地面摩擦立即截停；
	// 主导方（A）仅在缩放后具备明显起跳抬升（>= 120 cm/s）时切入 Falling，缩放为 0 时按接地状态自然回落 Walking/Falling。
	const bool bLeaderHighLaunch = (PairedState != nullptr)
		&& PairedState->Role == EPairedMovementRole::Leader
		&& PairedState->Params.FollowerLaunchParams.bEnableFollowerExitLaunch
		&& (PairedState->Params.FollowerLaunchParams.LaunchUpwardBoost * PairedState->Params.FollowerLaunchParams.LeaderExitVelocityScale) >= 120.0f;
	const bool bShouldLaunchIntoAir = (PairedState != nullptr)
		&& (PairedState->bLastExitLaunched
			|| (PairedState->Role == EPairedMovementRole::Follower
				&& PairedState->Params.FollowerLaunchParams.bEnableFollowerExitLaunch)
			|| bLeaderHighLaunch);
	if (bShouldLaunchIntoAir)
	{
		return DefaultModeNames::Falling;
	}
	return bHasWalkableFloor ? DefaultModeNames::Walking : DefaultModeNames::Falling;
}

FTransitionEvalResult UChaosPairedMovementExitCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (PairedState && PairedState->IsActive(Params.TimeStep))
	{
		bool bLeaderEndedSession = false;
		if (PairedState->Role == EPairedMovementRole::Follower)
		{
			if (const UPairedMovementSimulation* PairedSim = Cast<UPairedMovementSimulation>(Simulation))
			{
				FVector UnusedDir = FVector::ZeroVector;
				float UnusedSpeed = 0.0f;
				EPairedWallState UnusedWallState = EPairedWallState::None;
				FVector UnusedWallNormal = FVector::ZeroVector;
				bLeaderEndedSession = PairedSim->TryGetLeaderSessionEnded_PhysicsThread(
					PairedState->SessionId,
					Params.TimeStep.ServerFrame,
					UnusedDir,
					UnusedSpeed,
					UnusedWallState,
					UnusedWallNormal);
			}
		}
		if (!bLeaderEndedSession)
		{
			return FTransitionEvalResult::NoTransition;
		}
	}
	else if (PairedState
		&& PairedState->SessionId != 0
		&& PairedState->Role == EPairedMovementRole::Follower
		&& PairedState->Phase == EPairedMovementPhase::Active)
	{
		if (const UPairedMovementSimulation* PairedSim = Cast<UPairedMovementSimulation>(Simulation))
		{
			FVector UnusedLoc, UnusedVel, UnusedDir, UnusedNormal;
			EPairedWallState UnusedWallState = EPairedWallState::None;
			bool bUnusedTicked = false;
			EPairedMovementPhase LeaderPhase = EPairedMovementPhase::Active;
			int32 LeaderExpFrame = INDEX_NONE;
			if (PairedSim->TryGetLeaderState_PhysicsThread(
					PairedState->SessionId,
					Params.TimeStep.ServerFrame,
					UnusedLoc,
					UnusedVel,
					UnusedDir,
					UnusedWallState,
					UnusedNormal,
					bUnusedTicked,
					/*OutSpeed=*/nullptr,
					&LeaderPhase,
					&LeaderExpFrame)
				&& LeaderPhase == EPairedMovementPhase::WallFinish
				&& (LeaderExpFrame == INDEX_NONE || Params.TimeStep.ServerFrame < LeaderExpFrame))
			{
				return FTransitionEvalResult::NoTransition;
			}
		}
	}

	bool bHasWalkableFloor = false;
	if (Simulation)
	{
		if (const UMoverBlackboard* Blackboard = Simulation->GetBlackboard())
		{
			FFloorCheckResult FloorResult;
			if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
			{
				const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
				const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
				const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;
				bHasWalkableFloor = (FloorResult.FloorDist <= ExpectedFloorDist + 16.0f);
			}
		}
	}

	const FName ExitMode = ResolveExitModeName(PairedState, bHasWalkableFloor);
	return FTransitionEvalResult(ExitMode);
}

void UChaosPairedMovementExitCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	Super::Trigger_Implementation(Params);

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (Simulation && PairedState && PairedState->SessionId != 0)
	{
		TSharedPtr<FPairedMovementControlEffect> CleanupEffect = MakeShared<FPairedMovementControlEffect>();
		CleanupEffect->SessionId = PairedState->SessionId;
		CleanupEffect->bEndSession = true;
		if (PairedState->Role == EPairedMovementRole::Follower)
		{
			if (const UPairedMovementSimulation* PairedSim = Cast<UPairedMovementSimulation>(Simulation))
			{
				FVector LeaderExitDir = FVector::ZeroVector;
				float LeaderExitSpeed = 0.0f;
				EPairedWallState LeaderExitWallState = EPairedWallState::None;
				FVector LeaderExitWallNormal = FVector::ZeroVector;
				if (PairedSim->TryGetLeaderSessionEnded_PhysicsThread(
						PairedState->SessionId,
						Params.TimeStep.ServerFrame,
						LeaderExitDir,
						LeaderExitSpeed,
						LeaderExitWallState,
						LeaderExitWallNormal))
				{
					CleanupEffect->bUseExitLaunchOverride = true;
					CleanupEffect->InitialDirection = LeaderExitDir;
					CleanupEffect->ExitLaunchSpeed = LeaderExitSpeed;
					CleanupEffect->ExitWallState = LeaderExitWallState;
					CleanupEffect->ExitWallNormal = LeaderExitWallNormal;
				}
			}
		}
		Simulation->QueueInstantMovementEffect_Internal(CleanupEffect, /*bShouldRollBack=*/true);
	}
}
