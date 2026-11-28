#include "MoverMode/WorldTrigger/ChaosCharacterLaunchPadCheck.h"

#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "HAL/IConsoleManager.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanWorldTriggerEffects.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "WorldTrigger/WorldTriggerInputs.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanChaosMoverSimulation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterLaunchPadCheck)

namespace YanLaunchPadCVars
{
	static float DistanceTolerance = 150.0f;
	static FAutoConsoleVariableRef CVarLaunchPadDistanceTolerance(
		TEXT("p.YanMover.WorldTrigger.LaunchPadDistanceTolerance"),
		DistanceTolerance,
		TEXT("发射板触发空间校验的基础距离容差（cm）"));

	constexpr float MaxVelocitySlop          = 250.0f;
	constexpr float FallVelocityStepSlop     = 100.0f;
	constexpr float DefaultCapsuleRadius     = 42.0f;
	constexpr float DefaultCapsuleHalfHeight = 96.0f;

	bool IsWithinPad(const FMoverDefaultSyncState& SyncState, const FChaosMoverSimulationDefaultInputs* SimInputs, const FYanLaunchPadRegistration& Pad, const float VelocitySlop)
	{
		const float CapsuleRadius = SimInputs && SimInputs->PawnCollisionRadius > 0.0f ? SimInputs->PawnCollisionRadius : DefaultCapsuleRadius;
		const float CapsuleHalfHeight = SimInputs && SimInputs->PawnCollisionHalfHeight > 0.0f ? SimInputs->PawnCollisionHalfHeight : DefaultCapsuleHalfHeight;
		return FYanWorldTriggerRegistry::IsCapsuleWithinSphere(
			SyncState.GetLocation_WorldSpace(), CapsuleRadius, CapsuleHalfHeight, Pad.SphereCenter, Pad.SphereRadius, VelocitySlop);
	}
}

bool UChaosCharacterLaunchPadCheck::IsWithinReleaseBounds(const FMoverDefaultSyncState& SyncState, const FChaosMoverSimulationDefaultInputs* SimInputs, const FYanLaunchPadRegistration& Pad)
{
	return YanLaunchPadCVars::IsWithinPad(SyncState, SimInputs, Pad, 0.f);
}

void UChaosCharacterLaunchPadCheck::UpdateLaunchResidencies(FYanWorldTriggerState& State, const FMoverDefaultSyncState& SyncState,
	const FChaosMoverSimulationDefaultInputs* SimInputs, const FYanWorldTriggerRegistry& Registry)
{
	const float MaxTimingAllowance = FMath::Max(0.f, YanLaunchPadCVars::DistanceTolerance) + YanLaunchPadCVars::MaxVelocitySlop;
	State.LaunchExitGuardTriggerIds.RemoveAll([&](const int32 TriggerId)
	{
		FYanLaunchPadRegistration Pad;
		return !Registry.FindLaunchPad(TriggerId, Pad) || IsWithinReleaseBounds(SyncState, SimInputs, Pad)
			|| !YanLaunchPadCVars::IsWithinPad(SyncState, SimInputs, Pad, MaxTimingAllowance);
	});
	State.ActiveLaunchTriggerIds.RemoveAll([&](const int32 TriggerId)
	{
		FYanLaunchPadRegistration Pad;
		if (!Registry.FindLaunchPad(TriggerId, Pad))
		{
			return true;
		}
		if (IsWithinReleaseBounds(SyncState, SimInputs, Pad))
		{
			return false;
		}
		if (YanLaunchPadCVars::IsWithinPad(SyncState, SimInputs, Pad, MaxTimingAllowance))
		{
			State.LaunchExitGuardTriggerIds.AddUnique(TriggerId);
		}
		return true;
	});
	State.LaunchExitGuardTriggerIds.Sort();
}

UChaosCharacterLaunchPadCheck::UChaosCharacterLaunchPadCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;

	// 空中踩板（连续多块）时目标模式与当前相同，需允许重入才能触发 Trigger。
	// bFirstSubStepOnly 只约束状态机在单个 tick 内的子步；跨物理步复用同一输入包的去重靠请求序号，
	// 同一块发射板在角色离开前保留独立的驻留锁。
	bAllowModeReentry = true;
	bFirstSubStepOnly = true;
}

bool UChaosCharacterLaunchPadCheck::ResolveLaunch(const FSimulationTickParams& Params, FYanWorldLaunchEffect& OutEffect) const
{
	const UYanChaosMoverSimulation* YanSimulation = Cast<UYanChaosMoverSimulation>(Simulation);
	const FYanWorldTriggerRegistry* Registry      = YanSimulation ? YanSimulation->GetWorldTriggerRegistry() : nullptr;
	if (!Registry)
	{
		return false;
	}

	const FWorldTriggerInputs* WorldInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FWorldTriggerInputs>();
	if (!WorldInputs || !WorldInputs->bWantsWorldLaunch
	    || WorldInputs->WorldLaunchTriggerId == 0
	    || !FYanWorldTriggerState::IsNewLaunchRequest(Params.StartState.SyncState, WorldInputs->WorldLaunchRequestId)
	    || FYanWorldTriggerState::IsLaunchTriggerActive(Params.StartState.SyncState, WorldInputs->WorldLaunchTriggerId))
	{
		return false;
	}

	const FMoverDefaultSyncState* SyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!SyncState)
	{
		return false;
	}

	FYanLaunchPadRegistration Pad;
	if (!Registry->FindLaunchPad(WorldInputs->WorldLaunchTriggerId, Pad))
	{
		return false;
	}

	const FVector CurrentVelocity = SyncState->GetVelocity_WorldSpace();
	if (Pad.bDoNotActivateOnFallEntry && CurrentVelocity.Z < Pad.MinimumVerticalVelocityAllowed - YanLaunchPadCVars::FallVelocityStepSlop)
	{
		return false;
	}

	const FChaosMoverSimulationDefaultInputs* SimInputs = YanSimulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	const float StepSeconds  = FMath::Max(0.0f, Params.TimeStep.StepMs * 0.001f);
	const float VelocitySlop = FMath::Min(YanLaunchPadCVars::MaxVelocitySlop, static_cast<float>(CurrentVelocity.Size()) * StepSeconds * 2.0f);
	const float TimingAllowance = FMath::Max(0.f, YanLaunchPadCVars::DistanceTolerance) + VelocitySlop;
	if (!IsWithinReleaseBounds(*SyncState, SimInputs, Pad))
	{
		const auto* TriggerState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FYanWorldTriggerState>();
		if ((TriggerState && TriggerState->LaunchExitGuardTriggerIds.Contains(WorldInputs->WorldLaunchTriggerId))
			|| !YanLaunchPadCVars::IsWithinPad(*SyncState, SimInputs, Pad, TimingAllowance))
		{
			return false;
		}
	}

	const FVector PawnForward    = SyncState->GetOrientation_WorldSpace().Vector();
	const FVector LaunchVelocity = FYanWorldTriggerRegistry::ComputeLaunchPadVelocity(Pad, PawnForward);
	if (LaunchVelocity.IsNearlyZero())
	{
		return false;
	}

	OutEffect.RequestId                = WorldInputs->WorldLaunchRequestId;
	OutEffect.TriggerId                = WorldInputs->WorldLaunchTriggerId;
	OutEffect.VelocityOrImpulseToApply = LaunchVelocity;
	OutEffect.Mode                     = EChaosMoverVelocityEffectMode::AdditiveVelocity;
	return true;
}

FTransitionEvalResult UChaosCharacterLaunchPadCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	FYanWorldLaunchEffect ResolvedEffect;
	if (ResolveLaunch(Params, ResolvedEffect))
	{
		return FTransitionEvalResult(TransitionToMode);
	}

	return FTransitionEvalResult::NoTransition;
}

void UChaosCharacterLaunchPadCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation)
	{
		UE_LOG(LogChaosMover, Warning, TEXT("UChaosCharacterLaunchPadCheck 缺少 Simulation"));
		return;
	}

	TSharedPtr<FYanWorldLaunchEffect> LaunchEffect = MakeShared<FYanWorldLaunchEffect>();
	if (!ResolveLaunch(Params, *LaunchEffect))
	{
		return;
	}

	Simulation->QueueInstantMovementEffect_Internal(LaunchEffect);
}
