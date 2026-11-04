#include "Components/AimControlInputs.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AimControlInputs)

FMoverDataStructBase* FAimControlInputs::Clone() const
{
	return new FAimControlInputs(*this);
}

bool FAimControlInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	Ar.SerializeBits(&bHasAimControl, 1);
	if (bHasAimControl)
	{
		Ar << AimControlThrottle << AimCameraOffset << AimCameraRotation;
	}
	else if (Ar.IsLoading())
	{
		AimControlThrottle = 0;
		AimCameraOffset    = FVector::ZeroVector;
		AimCameraRotation  = FRotator::ZeroRotator;
	}

	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FAimControlInputs::GetScriptStruct() const
{
	return StaticStruct();
}

bool FAimControlInputs::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FAimControlInputs& Auth = static_cast<const FAimControlInputs&>(AuthorityState);
	return Auth.bHasAimControl != bHasAimControl
	       || (bHasAimControl && (Auth.AimControlThrottle != AimControlThrottle || !Auth.AimCameraOffset.Equals(AimCameraOffset) || !Auth.AimCameraRotation.Equals(AimCameraRotation)));
}

void FAimControlInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FAimControlInputs& Src = static_cast<const FAimControlInputs&>((Pct < 0.5f) ? From : To);
	bHasAimControl               = Src.bHasAimControl;
	AimControlThrottle           = Src.AimControlThrottle;
	AimCameraOffset              = Src.AimCameraOffset;
	AimCameraRotation            = Src.AimCameraRotation;
}

void FAimControlInputs::Merge(const FMoverDataStructBase& From)
{
	const FAimControlInputs& Src = static_cast<const FAimControlInputs&>(From);
	if (Src.bHasAimControl)
	{
		bHasAimControl     = true;
		AimControlThrottle = Src.AimControlThrottle;
		AimCameraOffset    = Src.AimCameraOffset;
		AimCameraRotation  = Src.AimCameraRotation;
	}
}

void FAimControlInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("bHasAimControl: %i | AimControlThrottle: %i | AimCameraOffset: (%.1f,%.1f,%.1f) | AimCameraRotation: (%.1f,%.1f,%.1f)\n", bHasAimControl, AimControlThrottle, AimCameraOffset.X, AimCameraOffset.Y, AimCameraOffset.Z, AimCameraRotation.Pitch, AimCameraRotation.Yaw, AimCameraRotation.Roll);
}

void FAimControlInputs::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}
