#include "MoverMode/Grappling/ChaosGrapplingEnterCheck.h"

#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoverDataModelTypes.h"
#include "MoverMode/Fatigue/YanFatigueState.h"
#include "MoverMode/Grappling/ChaosGrapplingExitCheck.h"
#include "MoverMode/Grappling/YanGrappleState.h"
#include "Physics/GenericPhysicsInterface.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosGrapplingEnterCheck)

namespace
{
	const FMoverInputAuthRegistration GrappleInputAuth(TEXT("Mover.Auth.Grapple"), EMoverInputAuthRule::Window,
		[](const FYanCharacterInputs& Inputs) -> int32 { return Inputs.bIsGrapplingActive || Inputs.bGrapplePullsTarget; },
		[](FYanCharacterInputs& Inputs)
		{
			Inputs.bIsGrapplingActive = false;
			Inputs.bGrapplePullsTarget = false;
			Inputs.GrappleAnchorPoint = FVector::ZeroVector;
			Inputs.GrappleHookLocation = FVector::ZeroVector;
			Inputs.GrappleTargetLocation = FVector::ZeroVector;
		});

	bool HasAnyGrappleTargetNear_PhysicsThread(const FChaosMoverSimulationDefaultInputs& SimInputs, const FVector& HookLocation, const float Radius)
	{
		if (YanMoverSecurity::HasBlockingObjectNear_PhysicsThread(SimInputs, HookLocation, Radius, ECC_Pawn))
		{
			return true;
		}

		// 检查静态/动态场景阻挡几何（使用角色自身的响应表排除纯空气钩点）
		TArray<FHitResult> Hits;
		if (Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs.World,
				Radius,
				Hits,
				HookLocation,
				HookLocation + FVector(0.0, 0.0, 1.0),
				SimInputs.CollisionChannel,
				SimInputs.CollisionQueryParams,
				SimInputs.CollisionResponseParams))
		{
			for (const FHitResult& Hit : Hits)
			{
				if (Hit.bBlockingHit || Hit.bStartPenetrating)
				{
					return true;
				}
			}
		}

		return false;
	}
}

UChaosGrapplingEnterCheck::UChaosGrapplingEnterCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UChaosGrapplingEnterCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FYanCharacterInputs*    YanInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	const FMoverDefaultSyncState* SyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!YanInputs || !SyncState || !YanInputs->bIsGrapplingActive)
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (!YanMoverSecurity::IsFiniteVector(YanInputs->GrappleHookLocation) || !YanMoverSecurity::IsFiniteVector(YanInputs->GrappleAnchorPoint))
	{
		return FTransitionEvalResult::NoTransition;
	}

	// 单次会话已超时，或刚刚松开尚处于重入底线冷却中时拒绝进入
	if (FYanGrappleState::IsDurationExpired(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs, MaxGrapplingDurationMs))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const bool bHasActiveGrappleSession = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FYanGrappleState>() != nullptr;
	if (!bHasActiveGrappleSession && FYanFatigueState::GetFatigue(Params.StartState.SyncState, MoverFatigueTags::Grapple) > 0.f)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FVector CurrentLocation   = SyncState->GetLocation_WorldSpace();
	const double  MaxHookDistSq     = FMath::Square(static_cast<double>(MaxHookDistance));
	if (FVector::DistSquared(CurrentLocation, YanInputs->GrappleHookLocation) > MaxHookDistSq
	    || FVector::DistSquared(CurrentLocation, YanInputs->GrappleAnchorPoint) > MaxHookDistSq)
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (UChaosGrapplingExitCheck::IsHookOutsideForwardHemisphere(Params.StartState.SyncState, Params.StartState.InputCmd))
	{
		return FTransitionEvalResult::NoTransition;
	}

	// 首次进入钩锁且存在真实物理世界时，校验钩点附近确实存在可附着的几何体或 Pawn，阻断凭空挂高空飞行
	if (!bHasActiveGrappleSession && Simulation && HookSurfaceVerifyRadius > 0.f)
	{
		if (const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>())
		{
			if (SimInputs->World && !HasAnyGrappleTargetNear_PhysicsThread(*SimInputs, YanInputs->GrappleHookLocation, HookSurfaceVerifyRadius))
			{
				return FTransitionEvalResult::NoTransition;
			}
		}
	}

	return FTransitionEvalResult(TransitionToMode);
}
