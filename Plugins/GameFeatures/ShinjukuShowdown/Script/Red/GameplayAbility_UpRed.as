/** E 键切换蓄力，周期 GE 增加 GojoRed，结束时清零。 */
class UGameplayAbility_UpRed : UYanGameplayAbility
{
	default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	default NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	default ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayEffect> ChargeEffectClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayEffect> ResetEffectClass;

	private FActiveGameplayEffectHandle ChargeEffect;

	//~Begin UGameplayAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		AActor Avatar = GetAvatarActorFromActorInfo();
		if (Avatar == nullptr || ChargeEffectClass.Get() == nullptr || ResetEffectClass.Get() == nullptr)
		{
			EndAbility();
			return;
		}
		if (Avatar.HasAuthority())
		{
			ChargeEffect = ApplyGameplayEffectToOwner(ChargeEffectClass);
		}
		UAbilityTask_WaitInputPress PressTask = AngelscriptAbilityTask::WaitInputPress(this, false);
		PressTask.OnPress.AddUFunction(this, n"HandleToggle");
		PressTask.ReadyForActivation();
	}

	UFUNCTION(BlueprintOverride)
	void OnEndAbility(bool bWasCancelled)
	{
		AActor Avatar = GetAvatarActorFromActorInfo();
		if (Avatar != nullptr && Avatar.HasAuthority())
		{
			RemoveGameplayEffectFromOwnerWithHandle(ChargeEffect);
			ApplyGameplayEffectToOwner(ResetEffectClass);
		}
	}
	//~End UGameplayAbility Interface

	UFUNCTION()
	private void HandleToggle(float32 TimeWaited)
	{
		EndAbility();
	}
}
