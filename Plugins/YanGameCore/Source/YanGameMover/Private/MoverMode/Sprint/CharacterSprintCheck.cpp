#include "MoverMode/Sprint/CharacterSprintCheck.h"

#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanFatigueEffects.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "MoverSimulationTypes.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.h"
#include "YanMoverDataModelTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterSprintCheck)

UCharacterSprintCheck::UCharacterSprintCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;

	// Re-enter Walking→Walking so that Trigger() is invoked; evaluated only on the first sub-step
	// to prevent multiple impulses within a single Mover update tick.
	bAllowModeReentry = true;
	bFirstSubStepOnly = true;
}

FTransitionEvalResult UCharacterSprintCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (FYanFatigueState::GetFatigue(Params.StartState.SyncState, MoverFatigueTags::SprintDash) > 0.f)
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (UMoverComponent* MoverComp = GetMoverComponent())
	{
		if (const UMoverBlackboard* Blackboard = Simulation->GetBlackboard_Mutable())
		{
			FFloorCheckResult FloorResult;
			if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
			{
				if (const FYanCharacterInputs* YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>())
				{
					if (YanInputs && YanInputs->bIsSprintJustPressed)
					{
						return FTransitionEvalResult(FName("Walking"));
					}
				}
			}
		}
	}

	return FTransitionEvalResult::NoTransition;
}

void UCharacterSprintCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	UMoverComponent* MoverComp = GetMoverComponent();
	check(MoverComp)

	// Prefer the player's current move input direction (world space)
	FVector                        DashDir       = FVector::ZeroVector;
	const FCharacterDefaultInputs* DefaultInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	if (DefaultInputs)
	{
		DashDir = DefaultInputs->GetMoveInput_WorldSpace();
	}

	// Fall back to character's current facing when there is no directional input
	if (DashDir.IsNearlyZero())
	{
		if (DefaultInputs)
		{
			DashDir = DefaultInputs->ControlRotation.Vector();
		}
	}

	// Project onto horizontal plane to avoid gaining vertical velocity on slopes
	DashDir.Z = 0.f;
	if (DashDir.IsNearlyZero())
	{
		return;
	}
	DashDir = DashDir.GetSafeNormal();

	// 优先走支持回滚记账的 ChaosMover 瞬时效果，阻断持续置脉冲位无限叠速
	if (Simulation)
	{
		TSharedPtr<FYanFatigueVelocityEffect> FatigueEffect = MakeShared<FYanFatigueVelocityEffect>();
		FatigueEffect->VelocityOrImpulseToApply             = DashDir * DashImpulseSpeed;
		FatigueEffect->Mode                                 = EChaosMoverVelocityEffectMode::AdditiveVelocity;
		FatigueEffect->Channel                              = MoverFatigueTags::SprintDash;
		FatigueEffect->FatigueCost                          = 1.f;
		FatigueEffect->RecoveryPerSecond                    = (CooldownSeconds > 0.f) ? (1.f / CooldownSeconds) : 100.f;
		FatigueEffect->bRecoverAfterLanding                 = false;
		Simulation->QueueInstantMovementEffect_Internal(FatigueEffect);
		return;
	}

	// Inject additive horizontal velocity impulse
	TSharedPtr<FApplyVelocityEffect> Effect = MakeShared<FApplyVelocityEffect>();
	Effect->VelocityToApply                 = DashDir * DashImpulseSpeed;
	Effect->bAdditiveVelocity               = true;
	MoverComp->QueueInstantMovementEffect(Effect);
}
