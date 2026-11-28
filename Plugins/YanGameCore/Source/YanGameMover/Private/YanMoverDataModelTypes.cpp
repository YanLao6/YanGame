#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanMoverDataModelTypes)

FMoverDataStructBase* FYanCharacterInputs::Clone() const
{
	return new FYanCharacterInputs(*this);
}

bool FYanCharacterInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	// 每个 bool 只占 1 bit，极致节省带宽
	Ar.SerializeBits(&bWantsToSlide, 1);
	Ar.SerializeBits(&bIsSprintJustPressed, 1);
	Ar.SerializeBits(&bIsSprintPressed, 1);
	Ar.SerializeBits(&bIsGrapplingActive, 1);
	Ar.SerializeBits(&bWantsToDetachFromWall, 1);
	Ar.SerializeBits(&bWantsToAirDash, 1);
	Ar.SerializeBits(&bWantsToBlink, 1);
	Ar.SerializeBits(&bWantsToClinch, 1);
	Ar.SerializeBits(&bWantsToBreakFree, 1);
	Ar.SerializeBits(&bGrapplePullsTarget, 1);
	Ar.SerializeBits(&bWantsToWallGrind, 1);
	// 锚点仅在钩锁激活时有意义，始终随输入上传以支持服务器 re-simulation
	Ar << GrappleAnchorPoint;
	Ar << GrappleHookLocation;
	Ar << GrappleRopeLength;
	// 目标位置只在钩到人时有效，仅此时上传以省去其余帧的带宽
	if (bGrapplePullsTarget)
	{
		Ar << GrappleTargetLocation;
	}
	if (bWantsToAirDash)
	{
		Ar << AirDashRequestId;
		Ar << AirDashActivationId;
	}
	else if (Ar.IsLoading())
	{
		AirDashRequestId = 0;
		AirDashActivationId = 0;
	}
	// 脉冲序号与载荷一起传输，其余帧不占额外带宽。
	if (bWantsToBlink)
	{
		Ar << BlinkRequestId;
		Ar << BlinkActivationId;
		Ar << BlinkTargetPoint;
	}
	else if (Ar.IsLoading())
	{
		BlinkRequestId = 0;
		BlinkActivationId = 0;
		BlinkTargetPoint = FVector::ZeroVector;
	}
	if (Ar.IsLoading())
	{
		AuthorizedAirDashDirection.Reset();
		bHasServerWallGrindInput = false;
	}
	// 贴身落位点与下落基准同理，只在脉冲帧有效
	if (bWantsToClinch)
	{
		Ar << ClinchAnchorPoint;
		Ar << ClinchFallStartSimTimeMs;
	}
	if (Ar.IsLoading())
	{
		WallGrindPath.Reset();
		WallGrindEntrySpeed = 0.f;
		WallGrindStartSimTimeMs = 0.0;
	}
	bOutSuccess = true;
	return true;
}

UScriptStruct* FYanCharacterInputs::GetScriptStruct() const
{
	return StaticStruct();
}

bool FYanCharacterInputs::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FYanCharacterInputs& Auth = static_cast<const FYanCharacterInputs&>(AuthorityState);
	return Auth.bWantsToSlide != bWantsToSlide
	       || Auth.bIsSprintJustPressed != bIsSprintJustPressed
	       || Auth.bIsSprintPressed != bIsSprintPressed
	       || Auth.bIsGrapplingActive != bIsGrapplingActive
	       || Auth.bWantsToDetachFromWall != bWantsToDetachFromWall
	       || Auth.bWantsToAirDash != bWantsToAirDash
	       || Auth.bWantsToBlink != bWantsToBlink
	       || Auth.bWantsToClinch != bWantsToClinch
	       || Auth.bWantsToBreakFree != bWantsToBreakFree
	       || Auth.bGrapplePullsTarget != bGrapplePullsTarget
	       || !Auth.GrappleAnchorPoint.Equals(GrappleAnchorPoint)
	       || !Auth.GrappleHookLocation.Equals(GrappleHookLocation)
	       || !FMath::IsNearlyEqual(Auth.GrappleRopeLength, GrappleRopeLength)
	       // 终点只在脉冲帧上传，其余帧两端各自残留的旧值不具可比性
	       || (bGrapplePullsTarget && !Auth.GrappleTargetLocation.Equals(GrappleTargetLocation))
	       || (bWantsToAirDash && (Auth.AirDashRequestId != AirDashRequestId || Auth.AirDashActivationId != AirDashActivationId))
	       || (bWantsToBlink && (Auth.BlinkRequestId != BlinkRequestId || Auth.BlinkActivationId != BlinkActivationId
	                            || !Auth.BlinkTargetPoint.Equals(BlinkTargetPoint)))
	       || (bWantsToClinch && !Auth.ClinchAnchorPoint.Equals(ClinchAnchorPoint))
	       || (bWantsToClinch && !FMath::IsNearlyEqual(Auth.ClinchFallStartSimTimeMs, ClinchFallStartSimTimeMs))
	       || Auth.bWantsToWallGrind != bWantsToWallGrind;
}

void FYanCharacterInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	// bool 无法线性插值，直接按 Pct 取 From 或 To 的离散值
	const FYanCharacterInputs& Src = static_cast<const FYanCharacterInputs&>((Pct < 0.5f) ? From : To);
	bWantsToSlide                  = Src.bWantsToSlide;
	bIsSprintJustPressed           = Src.bIsSprintJustPressed;
	bIsSprintPressed               = Src.bIsSprintPressed;
	bIsGrapplingActive             = Src.bIsGrapplingActive;
	bWantsToDetachFromWall         = Src.bWantsToDetachFromWall;
	bWantsToAirDash                = Src.bWantsToAirDash;
	bWantsToBlink                  = Src.bWantsToBlink;
	AirDashRequestId               = Src.AirDashRequestId;
	BlinkRequestId                 = Src.BlinkRequestId;
	AirDashActivationId            = Src.AirDashActivationId;
	BlinkActivationId              = Src.BlinkActivationId;
	AuthorizedAirDashDirection.Reset();
	bHasServerWallGrindInput = false;
	bWantsToClinch                 = Src.bWantsToClinch;
	bWantsToBreakFree              = Src.bWantsToBreakFree;
	bGrapplePullsTarget            = Src.bGrapplePullsTarget;
	GrappleAnchorPoint             = Src.GrappleAnchorPoint;
	GrappleHookLocation            = Src.GrappleHookLocation;
	GrappleRopeLength              = Src.GrappleRopeLength;
	GrappleTargetLocation          = Src.GrappleTargetLocation;
	BlinkTargetPoint               = Src.BlinkTargetPoint;
	ClinchAnchorPoint              = Src.ClinchAnchorPoint;
	ClinchFallStartSimTimeMs       = Src.ClinchFallStartSimTimeMs;
	bWantsToWallGrind              = Src.bWantsToWallGrind;
	WallGrindPath                  = Src.WallGrindPath;
	WallGrindEntrySpeed            = Src.WallGrindEntrySpeed;
	WallGrindStartSimTimeMs        = Src.WallGrindStartSimTimeMs;
}

void FYanCharacterInputs::Merge(const FMoverDataStructBase& From)
{
	// 多个 InputProducer 同帧写入时取并集（任意一方按下即视为按下）
	const FYanCharacterInputs& Src = static_cast<const FYanCharacterInputs&>(From);
	bWantsToSlide                  |= Src.bWantsToSlide;
	bIsSprintJustPressed           |= Src.bIsSprintJustPressed;
	bIsSprintPressed               |= Src.bIsSprintPressed;
	bIsGrapplingActive             |= Src.bIsGrapplingActive;
	bWantsToDetachFromWall         |= Src.bWantsToDetachFromWall;
	bWantsToAirDash                |= Src.bWantsToAirDash;
	bWantsToBlink                  |= Src.bWantsToBlink;
	bWantsToClinch                 |= Src.bWantsToClinch;
	bWantsToBreakFree              |= Src.bWantsToBreakFree;
	bGrapplePullsTarget            |= Src.bGrapplePullsTarget;
	bWantsToWallGrind              |= Src.bWantsToWallGrind;
	// 汇合点只由钩锁 Ability 写入。发起者不该被牵引（对方悬空而自己站在地上）时
	// bIsGrapplingActive 为 false，但被钩者仍在被拉，故两个标志有其一即取值
	if (Src.bIsGrapplingActive || Src.bGrapplePullsTarget)
	{
		GrappleAnchorPoint = Src.GrappleAnchorPoint;
		GrappleHookLocation = Src.GrappleHookLocation;
		GrappleRopeLength  = Src.GrappleRopeLength;
	}
	if (Src.bGrapplePullsTarget)
	{
		GrappleTargetLocation = Src.GrappleTargetLocation;
	}
	if (Src.bWantsToAirDash && FMoverPulseState::IsNewRequest(Src.AirDashRequestId, AirDashRequestId))
	{
		AirDashRequestId = Src.AirDashRequestId;
		AirDashActivationId = Src.AirDashActivationId;
	}
	// 只接纳更新的脉冲，序号与瞬移终点必须来自同一输入。
	if (Src.bWantsToBlink && FMoverPulseState::IsNewRequest(Src.BlinkRequestId, BlinkRequestId))
	{
		BlinkRequestId = Src.BlinkRequestId;
		BlinkActivationId = Src.BlinkActivationId;
		BlinkTargetPoint = Src.BlinkTargetPoint;
	}
	if (Src.bWantsToClinch)
	{
		ClinchAnchorPoint        = Src.ClinchAnchorPoint;
		ClinchFallStartSimTimeMs = Src.ClinchFallStartSimTimeMs;
	}
	if (Src.bWantsToWallGrind && !Src.WallGrindPath.IsEmpty())
	{
		WallGrindPath           = Src.WallGrindPath;
		WallGrindEntrySpeed     = Src.WallGrindEntrySpeed;
		WallGrindStartSimTimeMs = Src.WallGrindStartSimTimeMs;
	}
}

void FYanCharacterInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("GrappleHook: (%.1f,%.1f,%.1f) | ", GrappleHookLocation.X, GrappleHookLocation.Y, GrappleHookLocation.Z);
	Out.Appendf("bWantsToSlide: %i | bIsSprintJustPressed: %i | bIsSprintPressed: %i | bIsGrapplingActive: %i | bWantsToDetachFromWall: %i | bWantsToAirDash: %i | bWantsToBlink: %i | bWantsToClinch: %i | bWantsToBreakFree: %i | bGrapplePullsTarget: %i | GrappleAnchor: (%.1f,%.1f,%.1f) | GrappleRope: %.1f | GrappleTarget: (%.1f,%.1f,%.1f) | BlinkTarget: (%.1f,%.1f,%.1f) | ClinchAnchor: (%.1f,%.1f,%.1f) | ClinchFallStart: %.1f | bWantsToWallGrind: %i | WallGrindPathNum: %i | WallGrindEntrySpeed: %.1f | WallGrindStart: %.1f\n",
	            bWantsToSlide, bIsSprintJustPressed, bIsSprintPressed, bIsGrapplingActive, bWantsToDetachFromWall, bWantsToAirDash, bWantsToBlink, bWantsToClinch, bWantsToBreakFree, bGrapplePullsTarget,
	            GrappleAnchorPoint.X, GrappleAnchorPoint.Y, GrappleAnchorPoint.Z, GrappleRopeLength,
	            GrappleTargetLocation.X, GrappleTargetLocation.Y, GrappleTargetLocation.Z,
	            BlinkTargetPoint.X, BlinkTargetPoint.Y, BlinkTargetPoint.Z,
	            ClinchAnchorPoint.X, ClinchAnchorPoint.Y, ClinchAnchorPoint.Z, ClinchFallStartSimTimeMs,
	            bWantsToWallGrind, WallGrindPath.Num(), WallGrindEntrySpeed, WallGrindStartSimTimeMs);
}

void FYanCharacterInputs::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}

bool FMoverPulseState::IsNewRequest(int32 RequestId, int32 LastRequestId)
{
	if (RequestId <= 0)
	{
		return false;
	}
	if (LastRequestId == 0)
	{
		return true;
	}
	const int64 Delta = (static_cast<int64>(RequestId) - LastRequestId + MAX_int32) % MAX_int32;
	return Delta > 0 && Delta <= MAX_int32 / 2;
}

int32 FMoverPulseState::GetLastRequestId(FGameplayTag Channel) const
{
	return LastRequests.FindRef(Channel);
}

bool FMoverPulseState::TryConsume(FGameplayTag Channel, int32 RequestId)
{
	if (!Channel.IsValid() || !IsNewRequest(RequestId, GetLastRequestId(Channel)))
	{
		return false;
	}

	LastRequests.Add(Channel, RequestId);
	return true;
}

FMoverDataStructBase* FMoverPulseState::Clone() const
{
	return new FMoverPulseState(*this);
}

bool FMoverPulseState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	if (Ar.IsSaving() && LastRequests.Num() > MAX_uint8)
	{
		Ar.SetError();
		bOutSuccess = false;
		return false;
	}

	uint8 NumChannels = static_cast<uint8>(LastRequests.Num());
	Ar << NumChannels;
	if (Ar.IsLoading())
	{
		LastRequests.Reset();
		for (int32 Index = 0; Index < NumChannels && !Ar.IsError(); ++Index)
		{
			FGameplayTag Channel;
			int32 RequestId = 0;
			Channel.NetSerialize(Ar, Map, bOutSuccess);
			Ar << RequestId;
			if (!Channel.IsValid() || RequestId <= 0 || LastRequests.Contains(Channel))
			{
				Ar.SetError();
				break;
			}
			LastRequests.Add(Channel, RequestId);
		}
	}
	else
	{
		for (const TPair<FGameplayTag, int32>& Entry : LastRequests)
		{
			FGameplayTag Channel = Entry.Key;
			int32 RequestId = Entry.Value;
			Channel.NetSerialize(Ar, Map, bOutSuccess);
			Ar << RequestId;
		}
	}
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FMoverPulseState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FMoverPulseState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FMoverPulseState& Auth = static_cast<const FMoverPulseState&>(AuthorityState);
	return !LastRequests.OrderIndependentCompareEqual(Auth.LastRequests);
}

void FMoverPulseState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	*this = static_cast<const FMoverPulseState&>(Pct < 0.5f ? From : To);
}
