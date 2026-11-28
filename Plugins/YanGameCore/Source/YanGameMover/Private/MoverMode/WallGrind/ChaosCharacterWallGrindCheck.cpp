#include "MoverMode/WallGrind/ChaosCharacterWallGrindCheck.h"

#include "Security/YanMoverAbilityAuth.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterWallGrindCheck)

namespace
{
	const FMoverInputAuthRegistration WallGrindInputAuth(TEXT("Mover.Auth.WallGrind"), EMoverInputAuthRule::Window,
		[](const FYanCharacterInputs& Inputs) -> int32 { return Inputs.bWantsToWallGrind; },
		[](FYanCharacterInputs& Inputs) { Inputs.bWantsToWallGrind = false; });
}

UChaosCharacterWallGrindCheck::UChaosCharacterWallGrindCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

bool UChaosCharacterWallGrindCheck::CanStartWallGrind(const FVector& Location, const FVector& Velocity, const TArray<FVector>& Path, float EntrySpeed) const
{
	if (Path.Num() < 2 || Path.Num() > YanMoverInputs::MaxWallGrindPathPoints
		|| !FMath::IsFinite(EntrySpeed) || EntrySpeed <= 0.f
		|| !YanMoverSecurity::IsFiniteVector(Location) || !YanMoverSecurity::IsFiniteVector(Velocity))
	{
		return false;
	}

	const float CurrentSpeed2D = static_cast<float>(Velocity.Size2D());
	const float AllowedEntrySpeed = FMath::Min(MaxEntrySpeed, CurrentSpeed2D * EntrySpeedSlackRatio + EntrySpeedFlatSlack);
	if (CurrentSpeed2D < MinImpactSpeed || EntrySpeed > AllowedEntrySpeed || !YanMoverSecurity::IsFiniteVector(Path[0]))
	{
		return false;
	}

	const FVector StartDelta = Path[0] - Location;
	if (StartDelta.SizeSquared2D() > FMath::Square(static_cast<double>(MaxStartOffset2D))
		|| FMath::Abs(StartDelta.Z) > MaxStartVerticalOffset)
	{
		return false;
	}

	const double MaxSegmentLengthSq = FMath::Square(static_cast<double>(MaxSegmentLength));
	double TotalLength = 0.0;
	for (int32 Index = 1; Index < Path.Num(); ++Index)
	{
		if (!YanMoverSecurity::IsFiniteVector(Path[Index]) || FMath::Abs(Path[Index].Z - Path[0].Z) > MaxPathHeightDrift)
		{
			return false;
		}

		const double SegmentLengthSq = FVector::DistSquared(Path[Index - 1], Path[Index]);
		if (SegmentLengthSq <= UE_DOUBLE_KINDA_SMALL_NUMBER || SegmentLengthSq > MaxSegmentLengthSq)
		{
			return false;
		}
		TotalLength += FMath::Sqrt(SegmentLengthSq);
		if (TotalLength > MaxTotalPathLength)
		{
			return false;
		}
	}

	return true;
}

FTransitionEvalResult UChaosCharacterWallGrindCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	return FTransitionEvalResult::NoTransition;
}

void UChaosCharacterWallGrindCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
}
