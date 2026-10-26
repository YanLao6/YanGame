#include "WorldTrigger/WorldTriggerInputs.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorldTriggerInputs)

FMoverDataStructBase* FWorldTriggerInputs::Clone() const
{
	return new FWorldTriggerInputs(*this);
}

bool FWorldTriggerInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	// 世界触发器的载荷只在脉冲帧有效，仅此时上传
	Ar.SerializeBits(&bWantsWorldLaunch, 1);
	if (bWantsWorldLaunch)
	{
		Ar << WorldLaunchRequestId;
		Ar << WorldLaunchVelocity;
	}
	Ar.SerializeBits(&bWantsWorldTeleport, 1);
	if (bWantsWorldTeleport)
	{
		Ar << WorldTeleportRequestId;
		Ar << WorldTeleportLocation;
		Ar << WorldTeleportRotation;
		Ar.SerializeBits(&bWorldTeleportOverridesVelocity, 1);
		if (bWorldTeleportOverridesVelocity)
		{
			Ar << WorldTeleportExitVelocity;
		}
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
	       || (bWantsWorldLaunch && !Auth.WorldLaunchVelocity.Equals(WorldLaunchVelocity))
	       || Auth.bWantsWorldTeleport != bWantsWorldTeleport
	       || (bWantsWorldTeleport && Auth.WorldTeleportRequestId != WorldTeleportRequestId)
	       || (bWantsWorldTeleport && !Auth.WorldTeleportLocation.Equals(WorldTeleportLocation))
	       || (bWantsWorldTeleport && !Auth.WorldTeleportRotation.Equals(WorldTeleportRotation))
	       || (bWantsWorldTeleport && Auth.bWorldTeleportOverridesVelocity != bWorldTeleportOverridesVelocity)
	       || (bWantsWorldTeleport && bWorldTeleportOverridesVelocity && !Auth.WorldTeleportExitVelocity.Equals(WorldTeleportExitVelocity));
}

void FWorldTriggerInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FWorldTriggerInputs& Src = static_cast<const FWorldTriggerInputs&>((Pct < 0.5f) ? From : To);
	bWantsWorldLaunch              = Src.bWantsWorldLaunch;
	WorldLaunchRequestId           = Src.WorldLaunchRequestId;
	WorldLaunchVelocity            = Src.WorldLaunchVelocity;
	bWantsWorldTeleport            = Src.bWantsWorldTeleport;
	WorldTeleportRequestId         = Src.WorldTeleportRequestId;
	WorldTeleportLocation          = Src.WorldTeleportLocation;
	WorldTeleportRotation          = Src.WorldTeleportRotation;
	bWorldTeleportOverridesVelocity = Src.bWorldTeleportOverridesVelocity;
	WorldTeleportExitVelocity      = Src.WorldTeleportExitVelocity;
}

void FWorldTriggerInputs::Merge(const FMoverDataStructBase& From)
{
	const FWorldTriggerInputs& Src = static_cast<const FWorldTriggerInputs&>(From);
	// 世界触发器的载荷只由触发器输入组件写入，取脉冲那一方的值
	bWantsWorldLaunch   |= Src.bWantsWorldLaunch;
	bWantsWorldTeleport |= Src.bWantsWorldTeleport;
	if (Src.bWantsWorldLaunch)
	{
		WorldLaunchRequestId = Src.WorldLaunchRequestId;
		WorldLaunchVelocity  = Src.WorldLaunchVelocity;
	}
	if (Src.bWantsWorldTeleport)
	{
		WorldTeleportRequestId          = Src.WorldTeleportRequestId;
		WorldTeleportLocation           = Src.WorldTeleportLocation;
		WorldTeleportRotation           = Src.WorldTeleportRotation;
		bWorldTeleportOverridesVelocity = Src.bWorldTeleportOverridesVelocity;
		WorldTeleportExitVelocity       = Src.WorldTeleportExitVelocity;
	}
}

void FWorldTriggerInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("bWantsWorldLaunch: %i | WorldLaunchRequestId: %u | WorldLaunchVelocity: (%.1f,%.1f,%.1f) | bWantsWorldTeleport: %i | WorldTeleportRequestId: %u | WorldTeleportLocation: (%.1f,%.1f,%.1f) | bWorldTeleportOverridesVelocity: %i\n",
	            bWantsWorldLaunch, WorldLaunchRequestId, WorldLaunchVelocity.X, WorldLaunchVelocity.Y, WorldLaunchVelocity.Z,
	            bWantsWorldTeleport, WorldTeleportRequestId, WorldTeleportLocation.X, WorldTeleportLocation.Y, WorldTeleportLocation.Z, bWorldTeleportOverridesVelocity);
}

void FWorldTriggerInputs::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}
