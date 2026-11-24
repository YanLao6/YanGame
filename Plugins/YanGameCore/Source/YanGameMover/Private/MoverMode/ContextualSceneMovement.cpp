#include "MoverMode/ContextualSceneMovement.h"

#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContextualSceneMovement)

namespace
{
	const FContextualScenePrediction* GetNewPrediction(const FMoverTickStartData& StartState)
	{
		const auto* Input = StartState.InputCmd.InputCollection.FindDataByType<FContextualScenePrediction>();
		const auto* Scene = StartState.SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		return Input && Input->RequestId != 0 && (!Scene || Scene->PredictionId != Input->RequestId) ? Input : nullptr;
	}
}

FMoverDataStructBase* FContextualScenePrediction::Clone() const
{
	return new FContextualScenePrediction(*this);
}

UScriptStruct* FContextualScenePrediction::GetScriptStruct() const
{
	return StaticStruct();
}

bool FContextualScenePrediction::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	if (Ar.IsLoading())
	{
		*this = FContextualScenePrediction();
	}
	bOutSuccess = true;
	return true;
}

bool FContextualScenePrediction::ShouldReconcile(const FMoverDataStructBase&) const
{
	return false;
}

void FContextualScenePrediction::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FContextualScenePrediction&>(Pct < 1.f ? From : To);
}

void FContextualScenePrediction::Merge(const FMoverDataStructBase& From)
{
	const auto& Other = static_cast<const FContextualScenePrediction&>(From);
	if (Other.RequestId != 0)
	{
		*this = Other;
	}
}

FMoverDataStructBase* FContextualSceneMovementState::Clone() const
{
	return new FContextualSceneMovementState(*this);
}

UScriptStruct* FContextualSceneMovementState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FContextualSceneMovementState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << PredictionId << SceneId << ReleaseTimeMs << AlignedLocation << AlignedRotation;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

bool FContextualSceneMovementState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const auto& Other = static_cast<const FContextualSceneMovementState&>(AuthorityState);
	return SceneId != Other.SceneId || ReleaseTimeMs != Other.ReleaseTimeMs
	       || !AlignedLocation.Equals(Other.AlignedLocation) || !AlignedRotation.Equals(Other.AlignedRotation);
}

void FContextualSceneMovementState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	*this = static_cast<const FContextualSceneMovementState&>(Pct < 1.f ? From : To);
}

bool FContextualSceneMovementState::IsLocked(const FMoverSyncState& State, double TimeMs)
{
	const auto* Scene = State.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
	return Scene && Scene->ReleaseTimeMs > TimeMs;
}

bool FContextualSceneAlignmentEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState)
{
	if (DurationMs <= 0.f)
	{
		if (auto* Scene = OutputState.SyncStateCollection.FindMutableDataByType<FContextualSceneMovementState>(); Scene && Scene->SceneId == RequestId)
		{
			Scene->ReleaseTimeMs = 0;
			return true;
		}
		return false;
	}

	if (!Super::ApplyMovementEffect_Async(Params, OutputState))
	{
		return false;
	}

	auto*      Pose     = OutputState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>();
	const bool bAligned = Pose && Pose->GetLocation_WorldSpace().Equals(TargetLocation, UE_KINDA_SMALL_NUMBER)
	                      && Pose->GetOrientation_WorldSpace().Quaternion().Equals(TargetRotation.Quaternion(), UE_KINDA_SMALL_NUMBER);
	auto& Scene = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FContextualSceneMovementState>();
	if (bPrediction)
	{
		Scene.PredictionId = RequestId;
		Scene.SceneId      = 0;
	}
	else if (bAligned)
	{
		Scene.SceneId = RequestId;
	}
	Scene.ReleaseTimeMs = bAligned ? Params.TimeStep->BaseSimTimeMs + DurationMs : 0;
	if (bAligned)
	{
		Scene.AlignedLocation = TargetLocation;
		Scene.AlignedRotation = TargetRotation;
		Pose->SetTransforms_WorldSpace(TargetLocation, TargetRotation, FVector::ZeroVector, FVector::ZeroVector);
		OutputState.LayeredMoves.Reset();
		OutputState.LayeredMoveInstances.Reset();
	}
	return true;
}

FInstantMovementEffect* FContextualSceneAlignmentEffect::Clone() const
{
	return new FContextualSceneAlignmentEffect(*this);
}

UScriptStruct* FContextualSceneAlignmentEffect::GetScriptStruct() const
{
	return StaticStruct();
}

void FContextualSceneAlignmentEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	Ar << RequestId << DurationMs << bPrediction;
}

const FName UContextualSceneMovementMode::ModeName(TEXT("ContextualScene"));

UContextualSceneMovementMode::UContextualSceneMovementMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsOnGround);
	Transitions.Add(CreateDefaultSubobject<UContextualSceneExitTransition>(TEXT("ExitScene")));
}

void UContextualSceneMovementMode::GenerateMove_Implementation(const FMoverSimContext&    SimContext,
                                                               const FMoverTickStartData& StartState,
                                                               const FMoverTimeStep&      TimeStep,
                                                               FProposedMove&             OutProposedMove) const
{
	OutProposedMove = FProposedMove();
}

void UContextualSceneMovementMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!StartingSyncState)
	{
		return;
	}

	FMoverDefaultSyncState& OutputSyncState   = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	OutputSyncState                           = *StartingSyncState;
	OutputState.MovementEndState.RemainingMs  = 0.0f;
	OutputState.MovementEndState.NextModeName = Params.StartState.SyncState.MovementMode;

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation
	? Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>()
	: nullptr;
	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		OutputSyncState.SetTransforms_WorldSpace(
			StartingSyncState->GetLocation_WorldSpace(),
			StartingSyncState->GetOrientation_WorldSpace(),
			FVector::ZeroVector,
			FVector::ZeroVector);
		return;
	}

	const FProposedMove& ProposedMove   = Params.ProposedMove;
	const bool           bHasRootMotion = (ProposedMove.MixMode == EMoveMixMode::OverrideAll)
	                                      || !ProposedMove.LinearVelocity.IsNearlyZero()
	                                      || !ProposedMove.AngularVelocityDegrees.IsNearlyZero();

	FVector  TargetPosition        = StartingSyncState->GetLocation_WorldSpace();
	FRotator TargetOrientation     = StartingSyncState->GetOrientation_WorldSpace();
	FVector  TargetVelocity        = FVector::ZeroVector;
	FVector  TargetAngularVelocity = FVector::ZeroVector;

	if (bHasRootMotion)
	{
		TargetPosition        += ProposedMove.LinearVelocity * DeltaSeconds;
		TargetVelocity        = ProposedMove.LinearVelocity - DefaultSimInputs->PhysicsObjectGravity * FVector::UpVector * DeltaSeconds;
		TargetAngularVelocity = ProposedMove.AngularVelocityDegrees;
		if (!ProposedMove.AngularVelocityDegrees.IsNearlyZero())
		{
			const FQuat DeltaQuat = FQuat::MakeFromRotationVector(FMath::DegreesToRadians(ProposedMove.AngularVelocityDegrees * DeltaSeconds));
			TargetOrientation     = (DeltaQuat * TargetOrientation.Quaternion()).Rotator();
		}
	}
	else
	{
		FFloorCheckResult FloorResult;
		if (const UMoverBlackboard* SimBlackboard = Simulation->GetBlackboard())
		{
			SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult);
		}

		const FVector UpDirection           = DefaultSimInputs->UpDir;
		const FVector PriorVerticalVelocity = StartingSyncState->GetVelocity_WorldSpace().ProjectOnToNormal(UpDirection);
		const FVector ProjectedVelocity     = PriorVerticalVelocity + DefaultSimInputs->Gravity * DeltaSeconds;
		TargetVelocity                      = ProjectedVelocity - DefaultSimInputs->PhysicsObjectGravity * FVector::UpVector * DeltaSeconds;

		if (FloorResult.IsWalkableFloor())
		{
			const float InitialHeightAboveFloor = FloorResult.FloorDist - GetTargetHeight();
			TargetPosition                      -= UpDirection * InitialHeightAboveFloor;
		}
		else
		{
			TargetPosition += ProjectedVelocity * DeltaSeconds;
		}
	}

	OutputSyncState.SetTransforms_WorldSpace(TargetPosition, TargetOrientation, TargetVelocity, TargetAngularVelocity);
}

UContextualSceneEnterTransition::UContextualSceneEnterTransition(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UContextualSceneEnterTransition::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (FContextualSceneMovementState::IsLocked(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs) || GetNewPrediction(Params.StartState))
	{
		return FTransitionEvalResult(UContextualSceneMovementMode::ModeName);
	}
	return FTransitionEvalResult::NoTransition;
}

void UContextualSceneEnterTransition::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation || FContextualSceneMovementState::IsLocked(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs))
	{
		return;
	}
	if (const FContextualScenePrediction* Input = GetNewPrediction(Params.StartState))
	{
		const auto Effect      = MakeShared<FContextualSceneAlignmentEffect>();
		Effect->TargetLocation = Input->Location;
		Effect->TargetRotation = Input->Rotation;
		Effect->RequestId      = Input->RequestId;
		Effect->DurationMs     = 750.f;
		Effect->bPrediction    = true;
		Simulation->QueueInstantMovementEffect_Internal(Effect);
	}
}

UContextualSceneExitTransition::UContextualSceneExitTransition(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UContextualSceneExitTransition::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (FContextualSceneMovementState::IsLocked(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs))
	{
		return FTransitionEvalResult::NoTransition;
	}

	FFloorCheckResult FloorResult;
	if (Simulation)
	{
		if (const UMoverBlackboard* SimBlackboard = Simulation->GetBlackboard())
		{
			SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult);
		}
	}
	return FTransitionEvalResult(FloorResult.IsWalkableFloor() ? DefaultModeNames::Walking : DefaultModeNames::Falling);
}
