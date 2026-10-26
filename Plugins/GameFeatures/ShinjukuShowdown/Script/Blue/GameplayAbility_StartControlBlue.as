/** 内部操控会话：结束时交还球的自主移动，已发射 Actor 的生命周期独立于 Ability。 */
class UGameplayAbility_StartControlBlue : UYanGameplayAbility
{
	default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	default NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;

	private AMoverAttractionActor ControlledBlue;

	//~Begin UGameplayAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		// TODO:: 由于as脚本对Gamefeature支持不够， Identifier 'UAimControlComponent' is not a data type 
		/*UAimControlComponent Control = UAimControlComponent::FindOrAdd(Cast<APawn>(GetAvatarActorFromActorInfo()));
		ControlledBlue = Control == nullptr ? nullptr : Cast<AMoverAttractionActor>(Control.GetControlledActor());*/
		if (ControlledBlue == nullptr || !ControlledBlue.IsAimControlled())
		{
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
