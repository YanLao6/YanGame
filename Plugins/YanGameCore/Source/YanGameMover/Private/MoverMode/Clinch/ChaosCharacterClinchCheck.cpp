#include "MoverMode/Clinch/ChaosCharacterClinchCheck.h"

#include "Security/YanMoverAbilityAuth.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterClinchCheck)

namespace
{
	const FMoverInputAuthRegistration ClinchInputAuth(TEXT("Mover.Auth.Clinch"), EMoverInputAuthRule::Window,
		[](const FYanCharacterInputs& Inputs) -> int32 { return Inputs.bWantsToClinch; },
		[](FYanCharacterInputs& Inputs)
		{
			Inputs.bWantsToClinch = false;
			Inputs.ClinchAnchorPoint = FVector::ZeroVector;
			Inputs.ClinchFallStartSimTimeMs = 0.0;
		});
}

UChaosCharacterClinchCheck::UChaosCharacterClinchCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;

}

FTransitionEvalResult UChaosCharacterClinchCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	return FTransitionEvalResult::NoTransition;
}

bool UChaosCharacterClinchCheck::CanClinchTo(const FVector& Location, const FVector& Velocity, const FVector& Anchor) const
{
	const FVector Delta = Anchor - Location;
	return YanMoverSecurity::IsFiniteVector(Delta) && YanMoverSecurity::IsFiniteVector(Velocity)
		&& Velocity.SizeSquared2D() >= FMath::Square(static_cast<double>(MinImpactSpeed))
		&& Delta.SizeSquared2D() <= FMath::Square(static_cast<double>(MaxAnchorDistance))
		&& FMath::Abs(Delta.Z) <= MaxVerticalAnchorOffset;
}
