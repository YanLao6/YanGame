#include "MoverMode/Sliding/CharacterSlideCheck.h"

#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "YanMoverDataModelTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "MoverEffect/YanFatigueEffects.h"
#include "MoverMode/Fatigue/YanFatigueState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterSlideCheck)

UCharacterSlideCheck::UCharacterSlideCheck(const FObjectInitializer& InitializerModule)
	:Super(InitializerModule)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UCharacterSlideCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (FYanFatigueState::GetFatigue(Params.StartState.SyncState, MoverFatigueTags::SlideReentry) > 0.f)
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (const UMoverBlackboard* Blackboard = Params.SimBlackboard)
	{
		FFloorCheckResult FloorResult;
		if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
		{
			const FCharacterDefaultInputs* DefaultInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
			if (DefaultInputs && !DefaultInputs->bIsJumpJustPressed)
			{
				const FYanCharacterInputs* YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
				if (YanInputs && YanInputs->bWantsToSlide)
				{
					if (const FMoverDefaultSyncState* SyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
					{
						const FVector Velocity = SyncState->GetVelocity_WorldSpace();
						if (FVector(Velocity.X, Velocity.Y, 0.f).Size() > MinSlideSpeed)
						{
							return FTransitionEvalResult(FName("Sliding"));
						}
					}
				}
			}
		}
	}

	return FTransitionEvalResult::NoTransition;
}

void UCharacterSlideCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation)
	{
		return;
	}

	// 无论本次是否还有前冲余量，进入滑铲即写入可回滚重入冷却，阻断高频翻转 bWantsToSlide 连切刷速
	if (MinSlideReentryIntervalSeconds > 0.f)
	{
		const TSharedPtr<FYanFatigueCostEffect> ReentryCooldownEffect = MakeShared<FYanFatigueCostEffect>();
		ReentryCooldownEffect->Channel                                = MoverFatigueTags::SlideReentry;
		ReentryCooldownEffect->FatigueCost                            = 1.f;
		ReentryCooldownEffect->RecoveryPerSecond                      = 1.f / MinSlideReentryIntervalSeconds;
		ReentryCooldownEffect->bRecoverAfterLanding                   = false;
		Simulation->QueueInstantMovementEffect_Internal(ReentryCooldownEffect);
	}

	if (SlideBoostSpeed <= 0.f)
	{
		return;
	}

	// 前冲方向优先取本帧移动输入（世界空间），无输入时回退到瞄准朝向
	FVector                        BoostDir      = FVector::ZeroVector;
	const FCharacterDefaultInputs* DefaultInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	if (DefaultInputs)
	{
		BoostDir = DefaultInputs->GetMoveInput_WorldSpace();
		if (BoostDir.IsNearlyZero())
		{
			BoostDir = DefaultInputs->ControlRotation.Vector();
		}
	}

	// 投影到水平面，避免在斜坡上获得竖直分量被弹起
	BoostDir.Z = 0.f;
	if (BoostDir.IsNearlyZero())
	{
		return;
	}
	BoostDir = BoostDir.GetSafeNormal();

	// 以 Additive 冲量一次性叠加到当前速度上（瞬时前冲，不覆盖原有速度），速度按滑铲疲劳度换算
	const float BoostSpeed = FYanFatigueState::ScaleByFatigue(Params.StartState.SyncState, MoverFatigueTags::Slide, SlideBoostSpeed, MinSlideBoostSpeed);
	if (BoostSpeed <= 0.f)
	{
		if (SlideFatigueCost > 0.f)
		{
			const TSharedPtr<FYanFatigueCostEffect> ExhaustedFatigueEffect = MakeShared<FYanFatigueCostEffect>();
			ExhaustedFatigueEffect->Channel                                = MoverFatigueTags::Slide;
			ExhaustedFatigueEffect->FatigueCost                            = SlideFatigueCost;
			ExhaustedFatigueEffect->RecoveryPerSecond                      = SlideFatigueRecoveryPerSecond;
			ExhaustedFatigueEffect->bRecoverAfterLanding                   = false;
			Simulation->QueueInstantMovementEffect_Internal(ExhaustedFatigueEffect);
		}
		return;
	}

	TSharedPtr<FYanFatigueVelocityEffect> Effect = MakeShared<FYanFatigueVelocityEffect>();
	Effect->VelocityOrImpulseToApply             = BoostDir * BoostSpeed;
	Effect->Mode                                 = EChaosMoverVelocityEffectMode::AdditiveVelocity;
	Effect->Channel                              = MoverFatigueTags::Slide;
	Effect->FatigueCost                          = SlideFatigueCost;
	Effect->RecoveryPerSecond                    = SlideFatigueRecoveryPerSecond;
	Simulation->QueueInstantMovementEffect_Internal(Effect);
}
