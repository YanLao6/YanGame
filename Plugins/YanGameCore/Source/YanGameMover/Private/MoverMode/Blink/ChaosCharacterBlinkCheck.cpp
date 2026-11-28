#include "MoverMode/Blink/ChaosCharacterBlinkCheck.h"

#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanFatigueEffects.h"
#include "MoverLayeredMove/YanBlinkToMove.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterBlinkCheck)

namespace
{
	// 容忍游戏线程胶囊扫描起点与物理线程 SyncState 之间的微小位置偏差（cm），避免正常满距离瞬移被截短产生预测分歧
	constexpr float BlinkDistanceSlack = 15.f;

	constexpr TCHAR BlinkAuthTagName[] = TEXT("Mover.Auth.Blink");

	FGameplayTag GetBlinkPulseChannel()
	{
		static const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(BlinkAuthTagName));
		return Tag;
	}

	using FPulseInput = FMoverInputAuthRegistration::FPulseInput;
	const FMoverInputAuthRegistration BlinkInputAuth(BlinkAuthTagName,
		[](const FYanCharacterInputs& Inputs, const FCharacterDefaultInputs*)
		{
			return Inputs.bWantsToBlink ? FPulseInput{Inputs.BlinkRequestId, Inputs.BlinkActivationId, Inputs.BlinkTargetPoint} : FPulseInput{};
		},
		[](FYanCharacterInputs& Inputs, const FPulseInput& Pulse)
		{
			Inputs.bWantsToBlink = Pulse.RequestId != 0;
			Inputs.BlinkRequestId = Pulse.RequestId;
			Inputs.BlinkActivationId = Pulse.ActivationId;
			Inputs.BlinkTargetPoint = Pulse.Payload;
		});
}

UChaosCharacterBlinkCheck::UChaosCharacterBlinkCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;

	// 目标模式常与当前模式相同（空中发起瞬移），需允许重入才能触发 Trigger；
	// 一次按键只应入队一个效果，故只在首个子步求值
	bAllowModeReentry = true;
	bFirstSubStepOnly = true;
}

FTransitionEvalResult UChaosCharacterBlinkCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FYanCharacterInputs*    YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	const FMoverDefaultSyncState* SyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!YanInputs || !SyncState || !YanInputs->bWantsToBlink || YanInputs->BlinkTargetPoint.IsZero()
	    || !YanMoverSecurity::IsFiniteVector(YanInputs->BlinkTargetPoint))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FMoverPulseState* PulseState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverPulseState>();
	if (!FMoverPulseState::IsNewRequest(YanInputs->BlinkRequestId, PulseState ? PulseState->GetLastRequestId(GetBlinkPulseChannel()) : 0)
	    || FYanFatigueState::GetFatigue(Params.StartState.SyncState, MoverFatigueTags::Blink) > 0.f)
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (FVector::DistSquared(SyncState->GetLocation_WorldSpace(), YanInputs->BlinkTargetPoint) <= UE_KINDA_SMALL_NUMBER)
	{
		return FTransitionEvalResult::NoTransition;
	}

	return FTransitionEvalResult(TransitionToMode);
}

FVector UChaosCharacterBlinkCheck::ComputeSanitizedTarget(const FVector& StartLocation, const FVector& RequestedTarget) const
{
	if (!YanMoverSecurity::IsFiniteVector(StartLocation) || !YanMoverSecurity::IsFiniteVector(RequestedTarget))
	{
		return StartLocation;
	}

	FVector Delta = RequestedTarget - StartLocation;

	// 1. 钳制高度差与水平最大距离，剥夺全图超高速位移与高空飞天能力
	Delta.Z                     = FMath::Clamp(Delta.Z, -static_cast<double>(MaxVerticalOffset), static_cast<double>(MaxVerticalOffset));
	const FVector Delta2D       = FVector(Delta.X, Delta.Y, 0.0);
	const double  AllowedMaxLen = FMath::Max(MaxBlinkDistance, 0.f) + BlinkDistanceSlack;
	if (Delta2D.SizeSquared() > FMath::Square(AllowedMaxLen))
	{
		const FVector Clamped2D = Delta2D.GetSafeNormal() * AllowedMaxLen;
		Delta.X                 = Clamped2D.X;
		Delta.Y                 = Clamped2D.Y;
	}

	FVector SanitizedTarget = StartLocation + Delta;

	// 2. 物理线程球体扫掠复核直线障碍，防止伪造墙后终点顶墙挤压穿透
	if (Simulation)
	{
		if (const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>())
		{
			if (SimInputs->World)
			{
				SanitizedTarget = YanMoverSecurity::SweepClampedTarget_PhysicsThread(*SimInputs, StartLocation, SanitizedTarget, /*SurfaceClearance=*/2.0f);
			}
		}
	}

	return SanitizedTarget;
}

void UChaosCharacterBlinkCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation)
	{
		UE_LOG(LogChaosMover, Warning, TEXT("UChaosCharacterBlinkCheck 缺少 Simulation"));
		return;
	}

	const FYanCharacterInputs*    YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	const FMoverDefaultSyncState* SyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!YanInputs || !SyncState || !YanMoverSecurity::IsFiniteVector(YanInputs->BlinkTargetPoint))
	{
		UE_LOG(LogChaosMover, Warning, TEXT("UChaosCharacterBlinkCheck 缺少解算瞬移轨迹所需的输入或状态"));
		return;
	}

	const FVector StartLocation   = SyncState->GetLocation_WorldSpace();
	const FVector SanitizedTarget = ComputeSanitizedTarget(StartLocation, YanInputs->BlinkTargetPoint);
	if (BlinkDurationMs <= 0.f || SanitizedTarget.Equals(StartLocation))
	{
		return;
	}

	// 消费记录独立于冷却；禁用冷却时也要消费请求。
	TSharedPtr<FYanFatigueCostEffect> CooldownEffect = MakeShared<FYanFatigueCostEffect>();
	CooldownEffect->Channel = MoverFatigueTags::Blink;
	CooldownEffect->PulseChannel = GetBlinkPulseChannel();
	CooldownEffect->PulseRequestId = YanInputs->BlinkRequestId;
	CooldownEffect->FatigueCost = MinBlinkIntervalSeconds > 0.f ? 1.f : 0.f;
	CooldownEffect->RecoveryPerSecond = MinBlinkIntervalSeconds > 0.f ? 1.f / MinBlinkIntervalSeconds : 0.f;
	Simulation->QueueInstantMovementEffect_Internal(CooldownEffect);

	// 起点取仿真状态而非 Actor 位置：后者属 game-thread 状态，重模拟时两端不保证一致
	TSharedPtr<FYanLayeredMove_BlinkTo> BlinkMove = MakeShared<FYanLayeredMove_BlinkTo>();
	BlinkMove->BlinkRequestId                     = YanInputs->BlinkRequestId;
	BlinkMove->StartLocation                      = StartLocation;
	BlinkMove->TargetLocation                     = SanitizedTarget;
	BlinkMove->DurationMs                         = BlinkDurationMs;
	BlinkMove->EaseExponent                       = EaseExponent;
	// 模式切换已由本 Transition 的 TransitionToMode 完成，效果内不再重复强制
	BlinkMove->ForceMovementMode = NAME_None;

	Simulation->QueueLayeredMove_Internal(BlinkMove);
}
