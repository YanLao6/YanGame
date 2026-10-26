/** 内部操控会话：结束时交还球的自主移动，已发射 Actor 的生命周期独立于 Ability。 */
class UGameplayAbility_StartControlBlue : UYanGameplayAbility
{
	default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	default NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;

	private AMoverAttractionActor ControlledBlue;

	//~Begin UGameplayAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbilityFromEvent(FGameplayEventData EventData)
	{
		ControlledBlue = Cast<AMoverAttractionActor>(EventData.OptionalObject);
		if (!IsValid(ControlledBlue) || ControlledBlue.GetOwner() != GetAvatarActorFromActorInfo() || !ControlledBlue.IsAimControlled())
		{
			ControlledBlue = nullptr;
			EndAbility();
			return;
		}
		ControlledBlue.OnDestroyed.AddUFunction(this, n"HandleBlueDestroyed");
	}

	UFUNCTION(BlueprintOverride)
	void OnEndAbility(bool bWasCancelled)
	{
		if (IsValid(ControlledBlue))
		{
			ControlledBlue.OnDestroyed.Unbind(this, n"HandleBlueDestroyed");
			ControlledBlue.ReleaseControl();
		}
		ControlledBlue = nullptr;
	}
	//~End UGameplayAbility Interface

	UFUNCTION()
	private void HandleBlueDestroyed(AActor DestroyedActor)
	{
		EndAbility();
	}
}
