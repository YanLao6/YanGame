#include "Throw/ThrowActivationTargetData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowActivationTargetData)

bool FThrowActivationTargetData::NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess)
{
	Ar << TargetServerFrame;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}
