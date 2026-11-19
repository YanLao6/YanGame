#include "Throw/ChaosThrowMode.h"

#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "Throw/ThrowSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosThrowMode)

const FName UChaosThrowMode::ModeName(TEXT("Throw"));

UChaosThrowMode::UChaosThrowMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

void UChaosThrowMode::GenerateMove_Implementation(const FMoverSimContext&    SimContext,
                                                  const FMoverTickStartData& StartState,
                                                  const FMoverTimeStep&      TimeStep,
                                                  FProposedMove&             OutProposedMove) const
{
	OutProposedMove                            = FProposedMove();
	const FThrowSyncState*        Throw        = StartState.SyncState.SyncStateCollection.FindDataByType<FThrowSyncState>();
	const FMoverDefaultSyncState* DefaultState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const float                   DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!Throw || !DefaultState || !Throw->IsMovementLocked() || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	OutProposedMove.LinearVelocity = ((Throw->TargetLocation - DefaultState->GetLocation_WorldSpace()) / DeltaSeconds).GetClampedToMaxSize(
		FMath::Max(1.0f, MaxCorrectionSpeed));
	OutProposedMove.AngularVelocityDegrees = FVector(0.0,
		0.0,
		FMath::FindDeltaAngleDegrees(DefaultState->GetOrientation_WorldSpace().Yaw, Throw->TargetYaw) / DeltaSeconds);
	// UChaosFlyingMode 会补偿本物理步的重力；此处保留该原生执行路径。
}
