#include "MoverMode/WorldTrigger/ChaosCharacterTeleporterCheck.h"

#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "HAL/IConsoleManager.h"
#include "MoverDataModelTypes.h"
#include "MoverEffect/YanWorldTriggerEffects.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "WorldTrigger/WorldTriggerInputs.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanChaosMoverSimulation.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterTeleporterCheck)

namespace YanTeleporterCVars
{
	static float DistanceTolerance = 150.0f;
	static FAutoConsoleVariableRef CVarTeleporterDistanceTolerance(
		TEXT("p.YanMover.WorldTrigger.TeleporterDistanceTolerance"),
		DistanceTolerance,
		TEXT("传送门触发空间校验的基础距离容差（cm）"));

	constexpr float MaxVelocitySlop          = 250.0f;
	constexpr float DefaultCapsuleRadius     = 42.0f;
	constexpr float DefaultCapsuleHalfHeight = 96.0f;
}

namespace
{
	constexpr int32 PortalRequestWaitFrames = 6;

	bool IsNearPortal(const FYanTeleporterRegistration& Portal, const FMoverDefaultSyncState& State,
		const FChaosMoverSimulationDefaultInputs* SimInputs, float StepMs)
	{
		const float Radius = SimInputs && SimInputs->PawnCollisionRadius > 0.f ? SimInputs->PawnCollisionRadius : YanTeleporterCVars::DefaultCapsuleRadius;
		const float HalfHeight = SimInputs && SimInputs->PawnCollisionHalfHeight > 0.f ? SimInputs->PawnCollisionHalfHeight : YanTeleporterCVars::DefaultCapsuleHalfHeight;
		const float Travel = static_cast<float>(State.GetVelocity_WorldSpace().Size()) * FMath::Max(0.f, StepMs * 0.002f);
		const float Tolerance = FMath::Max(0.f, YanTeleporterCVars::DistanceTolerance) + FMath::Min(YanTeleporterCVars::MaxVelocitySlop, Travel);
		return FYanWorldTriggerRegistry::IsCapsuleWithinBox(State.GetLocation_WorldSpace(), Radius, HalfHeight,
			Portal.TriggerTransform, Portal.TriggerBoxExtent, Tolerance);
	}
}

UChaosCharacterTeleporterCheck::UChaosCharacterTeleporterCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;

	// 空中入门时目标模式与当前相同，需允许重入才能触发 Trigger。
	// bFirstSubStepOnly 只约束状态机在单个 tick 内的子步；跨物理步复用同一输入包的去重靠请求序号
	bAllowModeReentry = true;
	bFirstSubStepOnly = true;
}

void UChaosCharacterTeleporterCheck::UpdatePendingRequest(const UYanChaosMoverSimulation& Simulation, const FMoverTimeStep& TimeStep,
	const FWorldTriggerInputs* Inputs, FMoverSyncState& SyncState)
{
	auto* TriggerState = SyncState.SyncStateCollection.FindMutableDataByType<FYanWorldTriggerState>();
	if (TriggerState && !TriggerState->PendingTeleport.IsValidAtFrame(TimeStep.ServerFrame))
	{
		TriggerState->PendingTeleport = {};
	}
	if (TimeStep.ServerFrame == INDEX_NONE || !Inputs || !Inputs->bWantsWorldTeleport || Inputs->WorldTeleportTriggerId == 0
	    || !FMoverPulseState::IsNewRequest(Inputs->WorldTeleportRequestId, TriggerState ? TriggerState->LastAdmittedTeleportRequestId : 0))
	{
		return;
	}

	const auto* Registry = Simulation.GetWorldTriggerRegistry();
	const auto* DefaultState = SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const auto* SimInputs = Simulation.GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	FYanTeleporterRegistration Portal;
	if (!DefaultState || !Registry || !Registry->FindTeleporter(Inputs->WorldTeleportTriggerId, Portal)
	    || !IsNearPortal(Portal, *DefaultState, SimInputs, TimeStep.StepMs))
	{
		return;
	}

	auto& State = TriggerState ? *TriggerState : SyncState.SyncStateCollection.FindOrAddMutableDataByType<FYanWorldTriggerState>();
	State.LastAdmittedTeleportRequestId = Inputs->WorldTeleportRequestId;
	const int32 ExpiresAt = FMath::Min(TimeStep.ServerFrame, MAX_int32 - PortalRequestWaitFrames) + PortalRequestWaitFrames;
	State.PendingTeleport = {Inputs->WorldTeleportRequestId, Inputs->WorldTeleportTriggerId, ExpiresAt};
}

bool UChaosCharacterTeleporterCheck::ResolveTeleport(const FSimulationTickParams& Params, FYanWorldTeleportEffect& OutEffect) const
{
	const auto* YanSimulation = Cast<UYanChaosMoverSimulation>(Simulation);
	const auto* Registry = YanSimulation ? YanSimulation->GetWorldTriggerRegistry() : nullptr;
	const auto* TriggerState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FYanWorldTriggerState>();
	if (!Registry || !TriggerState || !TriggerState->PendingTeleport.IsValidAtFrame(Params.TimeStep.ServerFrame))
	{
		return false;
	}
	const FPendingPortalRequest& Request = TriggerState->PendingTeleport;
	const FPortalEntry* Entry = TriggerState->PortalEntries.FindByPredicate([&Request](const FPortalEntry& Candidate)
	{
		return Candidate.TriggerId == Request.TriggerId;
	});
	if (!Entry || Entry->bConsumed)
	{
		return false;
	}
	const auto* SyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const auto* SimInputs = YanSimulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	FYanTeleporterRegistration Portal;
	if (!SyncState || !Registry->FindTeleporter(Request.TriggerId, Portal) || !IsNearPortal(Portal, *SyncState, SimInputs, Params.TimeStep.StepMs))
	{
		return false;
	}
	const FVector PawnLocation = SyncState->GetLocation_WorldSpace();
	const auto* Destination = Portal.Destinations.FindByPredicate([Entry](const FYanTeleporterDestination& Candidate)
	{
		return Candidate.DestinationId == Entry->DestinationId;
	});
	if (!Destination)
	{
		return false;
	}
	const FVector EntryDirection = Entry->bEnteredFromFront ? -Portal.PortalNormal : Portal.PortalNormal;
	const float DeltaYaw = FMath::FindDeltaAngleDegrees(EntryDirection.ToOrientationRotator().Yaw, Destination->ExitForward.ToOrientationRotator().Yaw);

	FVector ExitLocation = Destination->ExitLocation;
	if (Portal.bKeepRelativeEntryUponExit)
	{
		const FTransform PawnTransform(SyncState->GetOrientation_WorldSpace(), PawnLocation);
		const FVector    EntryPosition = SimInputs
		                                     ? (SimInputs->PrimaryVisualComponentRelativeTransform * PawnTransform).GetLocation()
		                                     : PawnLocation;
		FVector Offset = FVector::PointPlaneProject(EntryPosition, Portal.PortalLocation, Portal.PortalNormal) - Portal.PortalLocation;
		Offset.Z       = FMath::Clamp(Offset.Z, 0.0, static_cast<double>(Portal.MaxRelativeOffsetZ));
		ExitLocation += Offset.RotateAngleAxis(DeltaYaw, FVector::UpVector);
	}

	FRotator ExitRotation = SyncState->GetOrientation_WorldSpace();
	ExitRotation.Yaw += DeltaYaw;

	OutEffect.RequestId                      = Request.RequestId;
	OutEffect.TriggerId                      = Request.TriggerId;
	OutEffect.DestinationId                  = Destination->DestinationId;
	OutEffect.CameraYawDelta                 = Portal.bForceDirection ? DeltaYaw : 0.f;
	OutEffect.TargetLocation                 = ExitLocation;
	OutEffect.TargetRotation                 = ExitRotation;
	OutEffect.bUseActorRotation              = false;
	OutEffect.bOverrideVelocityAfterTeleport = Portal.bLaunchOnTeleport;
	OutEffect.VelocityAfterTeleport          = Portal.bLaunchOnTeleport ? Destination->ExitForward * Portal.LaunchMultiplier : FVector::ZeroVector;
	return true;
}

FTransitionEvalResult UChaosCharacterTeleporterCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	FYanWorldTeleportEffect ResolvedEffect;
	if (ResolveTeleport(Params, ResolvedEffect))
	{
		return FTransitionEvalResult(TransitionToMode);
	}

	return FTransitionEvalResult::NoTransition;
}

void UChaosCharacterTeleporterCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation)
	{
		UE_LOG(LogChaosMover, Warning, TEXT("UChaosCharacterTeleporterCheck 缺少 Simulation"));
		return;
	}

	TSharedPtr<FYanWorldTeleportEffect> TeleportEffect = MakeShared<FYanWorldTeleportEffect>();
	if (!ResolveTeleport(Params, *TeleportEffect))
	{
		return;
	}

	Simulation->QueueInstantMovementEffect_Internal(TeleportEffect);
}
