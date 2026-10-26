/** 首次按键生成并操控，再次按键结束会话；服务器先保存属性快照，再取消蓄力。 */
class UGameplayAbility_SpawnBlue : UYanGameplayAbility
{
	default InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	default NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	default ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<AMoverAttractionActor> BlueActorClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FGameplayAttribute ChargeAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FGameplayAttribute MaximumChargeAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayEffect> ResetEffectClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayAbility> ChargeAbilityClass = UGameplayAbility_UpBlue;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayAbility> ControlAbilityClass = UGameplayAbility_StartControlBlue;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FGameplayTag ControlEventTag;

	private AMoverAttractionActor LaunchedBlue;
	private bool bOwnsControlSession = false;

	//~Begin UGameplayAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		APawn Avatar = Cast<APawn>(GetAvatarActorFromActorInfo());
		if (Avatar == nullptr)
		{
			EndAbility();
			return;
		}
		if (Avatar.HasAuthority())
		{
			UAngelscriptAbilitySystemComponent ASC = Cast<UAngelscriptAbilitySystemComponent>(GetAbilitySystemComponentFromActorInfo());
			if (ASC == nullptr || ControlAbilityClass.Get() == nullptr || ChargeAbilityClass.Get() == nullptr || !ControlEventTag.IsValid() || ASC.IsAbilityActive(ControlAbilityClass))
			{
				EndAbility();
				return;
			}
			bool bFoundCharge = false;
			bool bFoundMaximum = false;
			float Charge = AbilitySystem::GetFloatAttribute(Avatar, ChargeAttribute, bFoundCharge);
			float Maximum = AbilitySystem::GetFloatAttribute(Avatar, MaximumChargeAttribute, bFoundMaximum);
			if (!bFoundCharge || !bFoundMaximum || ResetEffectClass.Get() == nullptr)
			{
				EndAbility();
				return;
			}
			float ChargeAlpha = Math::Clamp(Charge / Math::Max(Maximum, 1.0f), 0.0f, 1.0f);
			LaunchedBlue = AMoverAttractionActor::SpawnCharged(Avatar, BlueActorClass, ChargeAlpha);
			if (LaunchedBlue == nullptr)
			{
				EndAbility();
				return;
			}
			FGameplayEventData Payload;
			Payload.EventTag = ControlEventTag;
			Payload.Instigator = Avatar;
			Payload.OptionalObject = LaunchedBlue;
			ASC.SendGameplayEvent(ControlEventTag, Payload);
			if (!ASC.IsAbilityActive(ControlAbilityClass))
			{
				LaunchedBlue.DestroyActor();
				EndAbility();
				return;
			}
			bOwnsControlSession = true;
			ASC.CancelAbility(ChargeAbilityClass);
			ApplyGameplayEffectToOwner(ResetEffectClass);
			LaunchedBlue.OnDestroyed.AddUFunction(this, n"HandleBlueDestroyed");
		}
		UAbilityTask_WaitInputPress PressTask = AngelscriptAbilityTask::WaitInputPress(this, false);
		PressTask.OnPress.AddUFunction(this, n"HandleReleaseControl");
		PressTask.ReadyForActivation();
	}

	UFUNCTION(BlueprintOverride)
	void OnEndAbility(bool bWasCancelled)
	{
		AActor Avatar = GetAvatarActorFromActorInfo();
		if (Avatar != nullptr && Avatar.HasAuthority() && bOwnsControlSession)
		{
			UAngelscriptAbilitySystemComponent ASC = Cast<UAngelscriptAbilitySystemComponent>(GetAbilitySystemComponentFromActorInfo());
			if (ASC != nullptr)
			{
				ASC.CancelAbility(ControlAbilityClass);
			}
			if (IsValid(LaunchedBlue))
			{
				LaunchedBlue.ReleaseControl();
			}
		}
		if (IsValid(LaunchedBlue))
		{
			LaunchedBlue.OnDestroyed.Unbind(this, n"HandleBlueDestroyed");
		}
		LaunchedBlue = nullptr;
		bOwnsControlSession = false;
	}
	//~End UGameplayAbility Interface

	UFUNCTION()
	private void HandleReleaseControl(float32 TimeWaited)
	{
		EndAbility();
	}

	UFUNCTION()
	private void HandleBlueDestroyed(AActor DestroyedActor)
	{
		EndAbility();
	}
}
