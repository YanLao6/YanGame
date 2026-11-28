#include "MoverMode/Dash/ChaosCharacterAirDashCheck.h"

#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanFatigueEffects.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterAirDashCheck)

namespace
{
	// 冷却为 0 时落地即完全恢复
	constexpr float InstantRecoveryPerSecond = 1.e6f;

	constexpr TCHAR AirDashAuthTagName[] = TEXT("Mover.Auth.AirDash");

	FGameplayTag GetAirDashPulseChannel()
	{
		static const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(AirDashAuthTagName));
		return Tag;
	}

	FVector ResolveDashDirection(const FCharacterDefaultInputs* CharacterInputs)
	{
		if (!CharacterInputs)
		{
			return FVector::ZeroVector;
		}
		const FVector MoveInput = CharacterInputs->GetMoveInput_WorldSpace();
		return (MoveInput.IsNearlyZero() ? CharacterInputs->ControlRotation.Vector() : MoveInput).GetSafeNormal2D();
	}

	using FPulseInput = FMoverInputAuthRegistration::FPulseInput;
	const FMoverInputAuthRegistration AirDashInputAuth(AirDashAuthTagName,
		[](const FYanCharacterInputs& Inputs, const FCharacterDefaultInputs* CharacterInputs)
		{
			return Inputs.bWantsToAirDash ? FPulseInput{Inputs.AirDashRequestId, Inputs.AirDashActivationId, ResolveDashDirection(CharacterInputs)} : FPulseInput{};
		},
		[](FYanCharacterInputs& Inputs, const FPulseInput& Pulse)
		{
			Inputs.bWantsToAirDash = Pulse.RequestId != 0;
			Inputs.AirDashRequestId = Pulse.RequestId;
			Inputs.AirDashActivationId = Pulse.ActivationId;
			Inputs.AuthorizedAirDashDirection.Reset();
			if (Inputs.bWantsToAirDash)
			{
				Inputs.AuthorizedAirDashDirection = Pulse.Payload;
			}
		});
}

UChaosCharacterAirDashCheck::UChaosCharacterAirDashCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;

	// 冲刺后通常仍处于同一空中模式，需允许重入才能触发 Trigger；
	// 一次按键只应施加一次冲量，故只在首个子步求值
	bAllowModeReentry = true;
	bFirstSubStepOnly = true;
}

FTransitionEvalResult UChaosCharacterAirDashCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FYanCharacterInputs* YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	if (!YanInputs || !YanInputs->bWantsToAirDash)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FMoverPulseState* PulseState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverPulseState>();
	if (!FMoverPulseState::IsNewRequest(YanInputs->AirDashRequestId, PulseState ? PulseState->GetLastRequestId(GetAirDashPulseChannel()) : 0)
	    || FYanFatigueState::GetFatigue(Params.StartState.SyncState, MoverFatigueTags::AirDash) > 0.f)
	{
		return FTransitionEvalResult::NoTransition;
	}

	return FTransitionEvalResult(TransitionToMode);
}

void UChaosCharacterAirDashCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation)
	{
		UE_LOG(LogChaosMover, Warning, TEXT("UChaosCharacterAirDashCheck 缺少 Simulation"));
		return;
	}

	const FYanCharacterInputs* YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	const FCharacterDefaultInputs* CharacterInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	if (!YanInputs)
	{
		return;
	}

	const FVector DashDir = YanInputs->AuthorizedAirDashDirection.IsSet()
		? YanInputs->AuthorizedAirDashDirection.GetValue() : ResolveDashDirection(CharacterInputs);
	if (DashDir.IsNearlyZero())
	{
		return;
	}

	TSharedPtr<FYanFatigueVelocityEffect> DashEffect = MakeShared<FYanFatigueVelocityEffect>();
	DashEffect->VelocityOrImpulseToApply             = DashDir * DashMagnitude;
	DashEffect->Mode                                 = EChaosMoverVelocityEffectMode::AdditiveVelocity;
	DashEffect->Channel                              = MoverFatigueTags::AirDash;
	DashEffect->PulseChannel                         = GetAirDashPulseChannel();
	DashEffect->PulseRequestId                       = YanInputs->AirDashRequestId;
	DashEffect->FatigueCost                          = 1.f;
	DashEffect->RecoveryPerSecond                    = (CooldownSeconds > 0.f) ? 1.f / CooldownSeconds : InstantRecoveryPerSecond;
	DashEffect->bRecoverAfterLanding                 = true;
	Simulation->QueueInstantMovementEffect_Internal(DashEffect);
}
