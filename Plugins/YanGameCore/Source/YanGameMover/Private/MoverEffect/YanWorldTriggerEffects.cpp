#include "MoverEffect/YanWorldTriggerEffects.h"

#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "MoverSimulationTypes.h"
#include "YanChaosMoverSimulation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanWorldTriggerEffects)

bool FYanWorldLaunchEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	// 使用输出状态的水位，同一步内先施加的效果也会推进该水位。
	if (!FYanWorldTriggerState::IsNewLaunchRequest(OutputState, RequestId))
	{
		return false;
	}

	// 先记序号与驻留板 ID；速度施加失败时也消费本次脉冲，不重试。
	FYanWorldTriggerState& TriggerState = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FYanWorldTriggerState>();
	TriggerState.LastLaunchRequestId    = RequestId;
	TriggerState.ActiveLaunchTriggerIds.AddUnique(TriggerId);
	TriggerState.ActiveLaunchTriggerIds.Sort();

	const bool bApplied = Super::ApplyMovementEffect_Async(ApplyEffectParams, OutputState);
	if (bApplied && TriggerId != 0 && ApplyEffectParams.TimeStep)
	{
		if (auto* Simulation = Cast<UYanChaosMoverSimulation>(ApplyEffectParams.Simulation))
		{
			Simulation->AddEvent(MakeShared<FMovementRequestResult>(*ApplyEffectParams.TimeStep, RequestId, TriggerId));
		}
	}
	return bApplied;
}

FInstantMovementEffect* FYanWorldLaunchEffect::Clone() const
{
	return new FYanWorldLaunchEffect(*this);
}

void FYanWorldLaunchEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	Ar << RequestId;
	Ar << TriggerId;
}

UScriptStruct* FYanWorldLaunchEffect::GetScriptStruct() const
{
	return FYanWorldLaunchEffect::StaticStruct();
}

FString FYanWorldLaunchEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("YanWorldLaunch #%d (trigger %d) velocity %s"), RequestId, TriggerId, *VelocityOrImpulseToApply.ToCompactString());
}

bool FYanWorldTeleportEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	const bool bApplied = Super::ApplyMovementEffect_Async(ApplyEffectParams, OutputState);
	const auto* DefaultState = OutputState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	auto& TriggerState = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FYanWorldTriggerState>();
	TriggerState.LastTeleportRequestId = RequestId;
	if (TriggerState.PendingTeleport.RequestId == RequestId && TriggerState.PendingTeleport.TriggerId == TriggerId)
	{
		TriggerState.PendingTeleport = {};
	}
	if (bApplied && DefaultState && DefaultState->GetLocation_WorldSpace().Equals(TargetLocation, UE_KINDA_SMALL_NUMBER))
	{
		if (auto* Entry = TriggerState.PortalEntries.FindByPredicate([this](const FPortalEntry& Candidate) { return Candidate.TriggerId == TriggerId; }))
		{
			Entry->bConsumed = true;
		}
		++TriggerState.TeleportCount;
		TriggerState.LastTeleportTriggerId = TriggerId;
		TriggerState.LastTeleportDestinationId = DestinationId;
		TriggerState.TeleportCameraYaw = FRotator::NormalizeAxis(TriggerState.TeleportCameraYaw + CameraYawDelta);
	}
	return bApplied;
}

FInstantMovementEffect* FYanWorldTeleportEffect::Clone() const
{
	return new FYanWorldTeleportEffect(*this);
}

void FYanWorldTeleportEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	Ar << RequestId << TriggerId << DestinationId << CameraYawDelta;
}

UScriptStruct* FYanWorldTeleportEffect::GetScriptStruct() const
{
	return FYanWorldTeleportEffect::StaticStruct();
}

FString FYanWorldTeleportEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("YanWorldTeleport #%d to %s"), RequestId, *TargetLocation.ToCompactString());
}
