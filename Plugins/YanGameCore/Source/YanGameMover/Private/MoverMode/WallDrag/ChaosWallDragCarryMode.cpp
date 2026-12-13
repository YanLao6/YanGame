#include "MoverMode/WallDrag/ChaosWallDragCarryMode.h"

#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosWallDragCarryMode)

const FName UChaosWallDragCarryMode::ModeName(TEXT("WallDragCarry"));
const FName UChaosWallDragCarriedMode::ModeName(TEXT("WallDragCarried"));

UChaosWallDragCarryMode::UChaosWallDragCarryMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsWallDragCarrying);
}

FVector UChaosWallDragCarryMode::ComputeSteeredCarryDirection(
	const FVector& InitialDirection,
	const FVector& CurrentDirection,
	const FVector& MoveInputWorld,
	const FRotator& ControlRotation,
	const FWallDragCarryParams& Params,
	const float DeltaSeconds)
{
	const FVector InitHoriz = InitialDirection.GetSafeNormal2D().IsNearlyZero()
		? FVector::ForwardVector
		: InitialDirection.GetSafeNormal2D();
	const FVector SafeCurrent = CurrentDirection.GetSafeNormal().IsNearlyZero()
		? InitHoriz
		: CurrentDirection.GetSafeNormal();
	const FVector CurHoriz = SafeCurrent.GetSafeNormal2D().IsNearlyZero()
		? InitHoriz
		: SafeCurrent.GetSafeNormal2D();

	if (DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return SafeCurrent;
	}

	const float AirControl = FMath::Clamp(Params.CarryAirControlRatio, 0.0f, 1.0f);
	const float MaxTurnRate = FMath::Max(1.0f, Params.MaxCarryTurnRateDegPerSec);
	const float MaxStepTurnDeg = MaxTurnRate * DeltaSeconds;
	const float MaxTotalYawOffset = FMath::Clamp(Params.MaxTotalSteerAngleDegrees, 0.0f, 175.0f);
	const float MaxPitchDeg = FMath::Clamp(Params.MaxPitchDegrees, 0.0f, 80.0f);

	const float InitYaw = InitHoriz.Rotation().Yaw;
	const float CurYaw = CurHoriz.Rotation().Yaw;

	// 仅取当前航向右侧分量：允许左右拐向墙面，彻底屏蔽反向刹车与瞬间掉头
	const FVector RightDir = FVector::CrossProduct(FVector::UpVector, CurHoriz).GetSafeNormal();
	const float LateralInput = !MoveInputWorld.IsNearlyZero()
		? static_cast<float>(FMath::Clamp(FVector::DotProduct(MoveInputWorld, RightDir), -1.0, 1.0))
		: 0.0f;

	const float DesiredYawDelta = FMath::Clamp(LateralInput * AirControl * MaxTurnRate * DeltaSeconds, -MaxStepTurnDeg, MaxStepTurnDeg);
	const float CurrentYawOffset = FRotator::NormalizeAxis(CurYaw - InitYaw);
	const float NextYawOffset = FMath::Clamp(CurrentYawOffset + DesiredYawDelta, -MaxTotalYawOffset, MaxTotalYawOffset);
	const float NextYaw = FRotator::NormalizeAxis(InitYaw + NextYawOffset);

	// 俯仰角以受限速率跟随玩家控制视角俯仰，允许将目标压向地面或抬向高墙
	const float CurPitch = FRotator::NormalizeAxis(SafeCurrent.Rotation().Pitch);
	const float DesiredPitch = FMath::Clamp(FRotator::NormalizeAxis(ControlRotation.Pitch), -MaxPitchDeg, MaxPitchDeg);
	const float MaxPitchStep = FMath::Max(1.0f, AirControl * MaxTurnRate) * DeltaSeconds;
	const float NextPitch = FMath::Clamp(
		CurPitch + FMath::Clamp(DesiredPitch - CurPitch, -MaxPitchStep, MaxPitchStep),
		-MaxPitchDeg,
		MaxPitchDeg);

	const FVector Result = FRotator(NextPitch, NextYaw, 0.0f).Vector().GetSafeNormal();
	return Result.IsNearlyZero() ? SafeCurrent : Result;
}

void UChaosWallDragCarryMode::GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	const FMoverDefaultSyncState* DefaultSync = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FWallDragCarrySyncState* CarryState = StartState.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSync || !CarryState || CarryState->Role != EWallDragCarryRole::Attacker
		|| !CarryState->IsActive(TimeStep.BaseSimTimeMs) || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FCharacterDefaultInputs* CharInputs = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector MoveInputWorld = CharInputs ? CharInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
	const FRotator ControlRotation = CharInputs ? CharInputs->ControlRotation : DefaultSync->GetOrientation_WorldSpace();

	const FVector SteeredDir = ComputeSteeredCarryDirection(
		CarryState->InitialDirection,
		CarryState->CurrentDirection,
		MoveInputWorld,
		ControlRotation,
		CarryState->Params,
		DeltaSeconds);

	FVector Velocity = SteeredDir * CarryState->Params.CarrySpeed;
	if (CarryState->Params.CarryGravityScale > 0.0f)
	{
		const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation
			? Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>()
			: nullptr;
		const FVector GravityDir = SimInputs ? -SimInputs->UpDir : FVector::DownVector;
		const double GravityMagnitude = (SimInputs && !SimInputs->Gravity.IsNearlyZero()) ? SimInputs->Gravity.Size() : 980.0;
		const double ElapsedSeconds = FMath::Max(0.0, (TimeStep.BaseSimTimeMs - CarryState->StartSimTimeMs) * 0.001);
		const double GravityDropSpeed = FMath::Min(
			GravityMagnitude * static_cast<double>(CarryState->Params.CarryGravityScale) * ElapsedSeconds,
			static_cast<double>(CarryState->Params.CarrySpeed) * 0.45);
		Velocity += GravityDir * GravityDropSpeed;
	}

	const float TargetYaw = SteeredDir.GetSafeNormal2D().IsNearlyZero()
		? DefaultSync->GetOrientation_WorldSpace().Yaw
		: SteeredDir.GetSafeNormal2D().Rotation().Yaw;
	const float DeltaYaw = FRotator::NormalizeAxis(TargetYaw - DefaultSync->GetOrientation_WorldSpace().Yaw);
	const float MaxTurnRate = FMath::Max(1.0f, CarryState->Params.MaxCarryTurnRateDegPerSec);
	const float YawRate = FMath::Clamp(DeltaYaw / DeltaSeconds, -MaxTurnRate, MaxTurnRate);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.LinearVelocity = Velocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);
}

void UChaosWallDragCarryMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FWallDragCarrySyncState* CarryState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FWallDragCarrySyncState>();
	const FMoverDefaultSyncState* DefaultSync = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!DefaultSync || !CarryState || CarryState->Role != EWallDragCarryRole::Attacker
		|| !CarryState->IsActive(Params.TimeStep.BaseSimTimeMs))
	{
		if (CarryState)
		{
			CarryState->Clear();
			OutputState.SyncState.SyncStateCollection.RemoveDataByType(FWallDragCarrySyncState::StaticStruct());
		}
		OutputState.MovementEndState.NextModeName = ExitMovementMode;
		OutputState.MovementEndState.RemainingMs = Params.TimeStep.StepMs;
		return;
	}

	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		const FCharacterDefaultInputs* CharInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
		const FVector MoveInputWorld = CharInputs ? CharInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
		const FRotator ControlRotation = CharInputs ? CharInputs->ControlRotation : DefaultSync->GetOrientation_WorldSpace();
		CarryState->CurrentDirection = ComputeSteeredCarryDirection(
			CarryState->InitialDirection,
			CarryState->CurrentDirection,
			MoveInputWorld,
			ControlRotation,
			CarryState->Params,
			DeltaSeconds);
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosWallDragCarriedMode::UChaosWallDragCarriedMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsWallDragCarrying);
}

void UChaosWallDragCarriedMode::GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	const FMoverDefaultSyncState* DefaultSync = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FWallDragCarrySyncState* CarryState = StartState.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSync || !CarryState || CarryState->Role != EWallDragCarryRole::Victim
		|| !CarryState->IsActive(TimeStep.BaseSimTimeMs) || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FVector DesiredAnchor = CarryState->ComputeExtrapolatedAnchor(TimeStep.BaseSimTimeMs);
	const FVector CurrentLocation = DefaultSync->GetLocation_WorldSpace();
	const float MaxSpeed = FMath::Max(100.0f, CarryState->Params.VictimFollowMaxSpeed);
	const FVector TrackingVelocity = ((DesiredAnchor - CurrentLocation) / DeltaSeconds).GetClampedToMaxSize(MaxSpeed);

	const float DeltaYaw = FRotator::NormalizeAxis(CarryState->TargetFacingYaw - DefaultSync->GetOrientation_WorldSpace().Yaw);
	const float MaxTurnRate = FMath::Max(1.0f, CarryState->Params.VictimTurnRateDegrees);
	const float YawRate = FMath::Clamp(DeltaYaw / DeltaSeconds, -MaxTurnRate, MaxTurnRate);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.LinearVelocity = TrackingVelocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);
}

void UChaosWallDragCarriedMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FWallDragCarrySyncState* CarryState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FWallDragCarrySyncState>();
	if (!CarryState || CarryState->Role != EWallDragCarryRole::Victim
		|| !CarryState->IsActive(Params.TimeStep.BaseSimTimeMs))
	{
		if (CarryState)
		{
			CarryState->Clear();
			OutputState.SyncState.SyncStateCollection.RemoveDataByType(FWallDragCarrySyncState::StaticStruct());
		}
		OutputState.MovementEndState.NextModeName = ExitMovementMode;
		OutputState.MovementEndState.RemainingMs = Params.TimeStep.StepMs;
		return;
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosWallDragCarryEnterCheck::UChaosWallDragCarryEnterCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UChaosWallDragCarryEnterCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FWallDragCarrySyncState* CarryState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
	if (!CarryState || !CarryState->IsActive(Params.TimeStep.BaseSimTimeMs))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FName TargetMode = (CarryState->Role == EWallDragCarryRole::Attacker) ? AttackerCarryModeName : VictimCarriedModeName;
	if (TargetMode.IsNone() || Params.StartState.SyncState.MovementMode == TargetMode)
	{
		return FTransitionEvalResult::NoTransition;
	}

	return FTransitionEvalResult(TargetMode);
}
