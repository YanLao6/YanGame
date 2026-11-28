#include "MoverMode/Grappling/YanGrappleState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanGrappleState)

bool FYanGrappleState::IsDurationExpired(const FMoverSyncState& SyncState, const double CurrentSimTimeMs, const float MaxDurationMs)
{
	if (MaxDurationMs <= 0.f)
	{
		return false;
	}

	const FYanGrappleState* State = SyncState.SyncStateCollection.FindDataByType<FYanGrappleState>();
	if (!State)
	{
		return false;
	}

	return (CurrentSimTimeMs - State->GrappleStartSimTimeMs) >= static_cast<double>(MaxDurationMs);
}

FMoverDataStructBase* FYanGrappleState::Clone() const
{
	return new FYanGrappleState(*this);
}

bool FYanGrappleState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);

	Ar << GrappleStartSimTimeMs;
	SerializePackedVector<10, 24>(InitialAnchorPoint, Ar);
	SerializePackedVector<10, 24>(InitialHookLocation, Ar);
	Ar.SerializeBits(&bHookedDynamicTarget, 1);

	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FYanGrappleState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FYanGrappleState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FYanGrappleState& Auth = static_cast<const FYanGrappleState&>(AuthorityState);
	return !FMath::IsNearlyEqual(Auth.GrappleStartSimTimeMs, GrappleStartSimTimeMs, 1.0)
	       || !Auth.InitialAnchorPoint.Equals(InitialAnchorPoint, 1.0f)
	       || !Auth.InitialHookLocation.Equals(InitialHookLocation, 1.0f)
	       || Auth.bHookedDynamicTarget != bHookedDynamicTarget;
}

void FYanGrappleState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	const FYanGrappleState& Src = static_cast<const FYanGrappleState&>((Pct < 0.5f) ? From : To);
	GrappleStartSimTimeMs       = Src.GrappleStartSimTimeMs;
	InitialAnchorPoint          = Src.InitialAnchorPoint;
	InitialHookLocation         = Src.InitialHookLocation;
	bHookedDynamicTarget        = Src.bHookedDynamicTarget;
}

void FYanGrappleState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("GrappleStart: %.1f | InitialAnchor: (%.1f,%.1f,%.1f) | DynamicTarget: %i\n",
	            GrappleStartSimTimeMs,
	            InitialAnchorPoint.X,
	            InitialAnchorPoint.Y,
	            InitialAnchorPoint.Z,
	            bHookedDynamicTarget);
}

bool FYanBreakFreePulseState::WasBreakFreePressedLastStep(const FMoverSyncState& SyncState)
{
	return SyncState.SyncStateCollection.FindDataByType<FYanBreakFreePulseState>() != nullptr;
}

FMoverDataStructBase* FYanBreakFreePulseState::Clone() const
{
	return new FYanBreakFreePulseState(*this);
}

bool FYanBreakFreePulseState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	return Super::NetSerialize(Ar, Map, bOutSuccess);
}

UScriptStruct* FYanBreakFreePulseState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FYanBreakFreePulseState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	return false;
}

void FYanBreakFreePulseState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
}
