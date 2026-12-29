#include "SukunaSlash/ChaosDestructionProfile.h"

#include "NiagaraSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDestructionProfile)

float UChaosDestructionProfile::EvaluateExternalStrain(const float ChargeAlpha) const
{
	return FMath::Lerp(MinExternalStrain, MaxExternalStrain, FMath::Clamp(ChargeAlpha, 0.0f, 1.0f));
}

UNiagaraSystem* UChaosDestructionProfile::ResolveSecondaryDebrisSystem(const EPhysicalSurface SurfaceType) const
{
	if (const TObjectPtr<UNiagaraSystem>* SurfaceOverride = SurfaceSecondaryDebrisOverrides.Find(SurfaceType))
	{
		if (IsValid(*SurfaceOverride))
		{
			return *SurfaceOverride;
		}
	}

	return IsValid(DefaultSecondaryDebrisSystem) ? DefaultSecondaryDebrisSystem.Get() : nullptr;
}
