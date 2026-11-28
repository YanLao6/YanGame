#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"

#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanWorldTriggerState)

bool FYanWorldTriggerState::IsNewLaunchRequest(const FMoverSyncState& SyncState, const int32 RequestId)
{
	const FYanWorldTriggerState* State = SyncState.SyncStateCollection.FindDataByType<FYanWorldTriggerState>();
	return FMoverPulseState::IsNewRequest(RequestId, State ? State->LastLaunchRequestId : 0);
}

FMoverDataStructBase* FYanWorldTriggerState::Clone() const
{
	return new FYanWorldTriggerState(*this);
}

bool FYanWorldTriggerState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);

	Ar << LastLaunchRequestId;
	Ar << LastTeleportRequestId << LastAdmittedTeleportRequestId << PendingTeleport.RequestId;
	if (PendingTeleport.RequestId != 0)
	{
		Ar << PendingTeleport.TriggerId << PendingTeleport.ExpiresAtFrame;
	}
	else if (Ar.IsLoading())
	{
		PendingTeleport = {};
	}
	Ar.SerializeIntPacked(TeleportCount);
	if (TeleportCount != 0)
	{
		Ar << LastTeleportTriggerId << LastTeleportDestinationId << TeleportCameraYaw;
	}
	else if (Ar.IsLoading())
	{
		LastTeleportTriggerId = 0;
		LastTeleportDestinationId = 0;
		TeleportCameraYaw = 0.f;
	}

	const auto SerializeTriggerIds = [&Ar](TArray<int32>& TriggerIds)
	{
		uint32 Count = TriggerIds.Num();
		Ar.SerializeIntPacked(Count);
		if (Ar.IsError() || Count > MAX_uint16)
		{
			Ar.SetError();
			return false;
		}
		if (Ar.IsLoading())
		{
			TriggerIds.SetNumUninitialized(Count);
		}
		for (int32& TriggerId : TriggerIds)
		{
			Ar << TriggerId;
		}
		return !Ar.IsError();
	};
	if (!SerializeTriggerIds(ActiveLaunchTriggerIds) || !SerializeTriggerIds(LaunchExitGuardTriggerIds))
	{
		bOutSuccess = false;
		return false;
	}

	uint32 PortalCount = PortalEntries.Num();
	Ar.SerializeIntPacked(PortalCount);
	if (Ar.IsError() || PortalCount > MAX_uint16)
	{
		Ar.SetError();
		bOutSuccess = false;
		return false;
	}
	if (Ar.IsLoading())
	{
		PortalEntries.SetNum(PortalCount);
	}
	for (FPortalEntry& Entry : PortalEntries)
	{
		Ar << Entry.TriggerId << Entry.DestinationId;
		Ar.SerializeBits(&Entry.bEnteredFromFront, 1);
		Ar.SerializeBits(&Entry.bConsumed, 1);
	}

	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FYanWorldTriggerState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FYanWorldTriggerState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FYanWorldTriggerState& Auth = static_cast<const FYanWorldTriggerState&>(AuthorityState);
	return Auth.LastLaunchRequestId != LastLaunchRequestId
	       || Auth.LastTeleportRequestId != LastTeleportRequestId
		       || Auth.LastAdmittedTeleportRequestId != LastAdmittedTeleportRequestId
		       || Auth.PendingTeleport != PendingTeleport
	       || Auth.TeleportCount != TeleportCount
	       || Auth.LastTeleportTriggerId != LastTeleportTriggerId
	       || Auth.LastTeleportDestinationId != LastTeleportDestinationId
	       || !FMath::IsNearlyEqual(Auth.TeleportCameraYaw, TeleportCameraYaw)
	       || Auth.ActiveLaunchTriggerIds != ActiveLaunchTriggerIds
	       || Auth.LaunchExitGuardTriggerIds != LaunchExitGuardTriggerIds
	       || Auth.PortalEntries != PortalEntries;
}

void FYanWorldTriggerState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	// 序号与驻留触发器标识无插值语义，按 Pct 取离散值
	const FYanWorldTriggerState& Src = static_cast<const FYanWorldTriggerState&>((Pct < 0.5f) ? From : To);
	LastLaunchRequestId   = Src.LastLaunchRequestId;
	LastTeleportRequestId = Src.LastTeleportRequestId;
	LastAdmittedTeleportRequestId = Src.LastAdmittedTeleportRequestId;
	PendingTeleport = Src.PendingTeleport;
	TeleportCount = Src.TeleportCount;
	LastTeleportTriggerId = Src.LastTeleportTriggerId;
	LastTeleportDestinationId = Src.LastTeleportDestinationId;
	TeleportCameraYaw = Src.TeleportCameraYaw;
	ActiveLaunchTriggerIds = Src.ActiveLaunchTriggerIds;
	LaunchExitGuardTriggerIds = Src.LaunchExitGuardTriggerIds;
	PortalEntries = Src.PortalEntries;
}

void FYanWorldTriggerState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("LastLaunchRequestId: %d | LastTeleportRequestId: %d | ActiveLaunchTriggerCount: %d\n",
	            LastLaunchRequestId, LastTeleportRequestId, ActiveLaunchTriggerIds.Num());
}

bool FTeleportPresentationState::Update(const FYanWorldTriggerState* State)
{
	if (!State)
	{
		*this = {};
		return false;
	}

	const bool bPresent = State->LastTeleportTriggerId != 0 && State->TeleportCount >= Count
		&& (State->TeleportCount != Count || State->LastTeleportTriggerId != TriggerId
		    || State->LastTeleportDestinationId != DestinationId);
	Count = State->TeleportCount;
	TriggerId = State->LastTeleportTriggerId;
	DestinationId = State->LastTeleportDestinationId;
	return bPresent;
}
