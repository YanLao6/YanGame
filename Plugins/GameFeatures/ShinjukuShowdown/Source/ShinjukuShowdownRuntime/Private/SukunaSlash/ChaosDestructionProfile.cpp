#include "SukunaSlash/ChaosDestructionProfile.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDestructionProfile)

float UChaosDestructionProfile::EvaluateExternalStrain(const float ChargeAlpha) const
{
	return FMath::Lerp(MinExternalStrain, MaxExternalStrain, FMath::Clamp(ChargeAlpha, 0.0f, 1.0f));
}
