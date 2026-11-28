#include "WorldTrigger/WorldTriggerInputs.h"

#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorldTriggerInputs)

FMoverDataStructBase* FWorldTriggerInputs::Clone() const
{
	return new FWorldTriggerInputs(*this);
}

bool FWorldTriggerInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);

	Ar.SerializeBits(&bWantsWorldLaunch, 1);
	if (bWantsWorldLaunch)
	{
		Ar << WorldLaunchRequestId << WorldLaunchTriggerId;
	}
	else if (Ar.IsLoading())
	{
		WorldLaunchRequestId = 0;
		WorldLaunchTriggerId = 0;
	}

	Ar.SerializeBits(&bWantsWorldTeleport, 1);
	if (bWantsWorldTeleport)
	{
		Ar << WorldTeleportRequestId << WorldTeleportTriggerId;
	}
	else if (Ar.IsLoading())
	{
		WorldTeleportRequestId = 0;
		WorldTeleportTriggerId = 0;
	}

	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FWorldTriggerInputs::GetScriptStruct() const
{
	return StaticStruct();
}

bool FWorldTriggerInputs::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FWorldTriggerInputs& Auth = static_cast<const FWorldTriggerInputs&>(AuthorityState);
	return Auth.bWantsWorldLaunch != bWantsWorldLaunch
	       || (bWantsWorldLaunch && Auth.WorldLaunchRequestId != WorldLaunchRequestId)
	       || (bWantsWorldLaunch && Auth.WorldLaunchTriggerId != WorldLaunchTriggerId)
	       || Auth.bWantsWorldTeleport != bWantsWorldTeleport
	       || (bWantsWorldTeleport && Auth.WorldTeleportRequestId != WorldTeleportRequestId)
	       || (bWantsWorldTeleport && Auth.WorldTeleportTriggerId != WorldTeleportTriggerId);
}

void FWorldTriggerInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FWorldTriggerInputs& Src = static_cast<const FWorldTriggerInputs&>((Pct < 0.5f) ? From : To);
	bWantsWorldLaunch = Src.bWantsWorldLaunch;
	WorldLaunchRequestId = Src.WorldLaunchRequestId;
	WorldLaunchTriggerId = Src.WorldLaunchTriggerId;
	bWantsWorldTeleport = Src.bWantsWorldTeleport;
	WorldTeleportRequestId = Src.WorldTeleportRequestId;
	WorldTeleportTriggerId = Src.WorldTeleportTriggerId;
}

void FWorldTriggerInputs::Merge(const FMoverDataStructBase& From)
{
	const FWorldTriggerInputs& Src = static_cast<const FWorldTriggerInputs&>(From);
	// 只允许更新的发射脉冲替换已合并的序号和板 ID。
	if (Src.bWantsWorldLaunch && FMoverPulseState::IsNewRequest(Src.WorldLaunchRequestId, bWantsWorldLaunch ? WorldLaunchRequestId : 0))
	{
		bWantsWorldLaunch = true;
		WorldLaunchRequestId = Src.WorldLaunchRequestId;
		WorldLaunchTriggerId = Src.WorldLaunchTriggerId;
	}
	bWantsWorldTeleport |= Src.bWantsWorldTeleport;
	if (Src.bWantsWorldTeleport)
	{
		WorldTeleportRequestId = Src.WorldTeleportRequestId;
		WorldTeleportTriggerId = Src.WorldTeleportTriggerId;
	}
}

void FWorldTriggerInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("bWantsWorldLaunch: %i | WorldLaunchRequestId: %d | WorldLaunchTriggerId: %d | bWantsWorldTeleport: %i | WorldTeleportRequestId: %d | WorldTeleportTriggerId: %d\n",
	            bWantsWorldLaunch, WorldLaunchRequestId, WorldLaunchTriggerId,
	            bWantsWorldTeleport, WorldTeleportRequestId, WorldTeleportTriggerId);
}

void FWorldTriggerInputs::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}
