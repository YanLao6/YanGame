/** 魔虚罗的服务器自主策略；移动意图交给现有 Mover InputProducer。 */
class AMahoragaPawn : AMahoraga
{
	UPROPERTY(EditDefaultsOnly, Category = "Mahoraga")
	float SearchRadius = 2500.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Mahoraga")
	float AttackDistance = 180.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Mahoraga")
	float FollowDistance = 350.0f;

	private APawn CombatTarget;
	private FVector Waypoint;
	private float SearchRemaining = 0.0f;
	private float AttackRemaining = 0.0f;

	//~Begin AMahoraga Interface
	UFUNCTION(BlueprintOverride)
	void UpdateAutonomy(float DeltaSeconds)
	{
		SearchRemaining -= DeltaSeconds;
		AttackRemaining -= DeltaSeconds;
		if (SearchRemaining <= 0.0f || (IsValid(CombatTarget) && !CanAttackTarget(CombatTarget)))
		{
			CombatTarget = FindCombatTarget(SearchRadius);
			SearchRemaining = 0.25f;
			AActor Destination = IsValid(CombatTarget) ? Cast<AActor>(CombatTarget) : Cast<AActor>(Summoner);
			Waypoint = IsValid(Destination) ? FindNavigationWaypoint(Destination.ActorLocation) : ActorLocation;
		}
		AActor Goal = IsValid(CombatTarget) ? Cast<AActor>(CombatTarget) : Cast<AActor>(Summoner);
		if (!IsValid(Goal))
		{
			return;
		}
		FVector ToGoal = Goal.ActorLocation - ActorLocation;
		ToGoal.Z = 0.0f;
		const float StopDistance = IsValid(CombatTarget) ? AttackDistance : FollowDistance;
		if (Controller != nullptr && !ToGoal.IsNearlyZero())
		{
			Controller.SetControlRotation(ToGoal.ToOrientationRotator());
		}
		if (ToGoal.Size() > StopDistance && !Combo.IsComboActive())
		{
			FVector Direction = Waypoint - ActorLocation;
			Direction.Z = 0.0f;
			AddMovementInput(Direction.GetSafeNormal());
		}
		else if (IsValid(CombatTarget) && ToGoal.Size() <= AttackDistance)
		{
			if (AttackRemaining <= 0.0f)
			{
				Combo.SubmitInput(Combo.AttackInputTag);
				AttackRemaining = 0.2f;
			}
		}
	}
	//~End AMahoraga Interface
}
