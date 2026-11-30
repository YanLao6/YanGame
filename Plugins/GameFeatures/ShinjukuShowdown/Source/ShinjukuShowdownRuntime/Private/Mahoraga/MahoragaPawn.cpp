#include "Mahoraga/MahoragaPawn.h"

#include "Combo/ComboComponent.h"
#include "GameFramework/Controller.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MahoragaPawn)

void AMahoragaPawn::UpdateAutonomy_Implementation(float DeltaSeconds)
{
	if (!Combo)
	{
		return;
	}

	SearchRemaining -= DeltaSeconds;
	AttackRemaining -= DeltaSeconds;
	if (SearchRemaining <= 0.0f || (CombatTarget.IsValid() && !CanAttackTarget(CombatTarget.Get())))
	{
		CombatTarget = FindCombatTarget(SearchRadius);
		SearchRemaining = 0.25f;
		const APawn* Destination = CombatTarget.IsValid() ? CombatTarget.Get() : Summoner.Get();
		Waypoint = Destination ? FindNavigationWaypoint(Destination->GetActorLocation()) : GetActorLocation();
	}

	const bool bHasCombatTarget = CombatTarget.IsValid();
	const APawn* Goal = bHasCombatTarget ? CombatTarget.Get() : Summoner.Get();
	if (!IsValid(Goal))
	{
		return;
	}

	FVector ToGoal = Goal->GetActorLocation() - GetActorLocation();
	ToGoal.Z = 0.0;
	const float StopDistance = bHasCombatTarget ? AttackDistance : FollowDistance;
	if (AController* PawnController = GetController(); PawnController && !ToGoal.IsNearlyZero())
	{
		PawnController->SetControlRotation(ToGoal.ToOrientationRotator());
	}

	const double Distance = ToGoal.Size();
	if (Distance > StopDistance && !Combo->IsComboActive())
	{
		FVector Direction = Waypoint - GetActorLocation();
		Direction.Z = 0.0;
		AddMovementInput(Direction.GetSafeNormal());
	}
	else if (bHasCombatTarget && Distance <= AttackDistance && AttackRemaining <= 0.0f)
	{
		Combo->SubmitInput(Combo->AttackInputTag);
		AttackRemaining = 0.2f;
	}
}
