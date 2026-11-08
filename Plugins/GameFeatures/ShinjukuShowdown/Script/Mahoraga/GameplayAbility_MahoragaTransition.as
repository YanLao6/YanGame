/** 可配置的短暂接续；结束清理由 GAS 和连招组件协调。 */
class UGameplayAbility_MahoragaTransition : UGameplayAbility_ComboTransition
{
	UPROPERTY(EditDefaultsOnly, Category = "Combo")
	float Duration = 0.06f;

	private FTimerHandle EndTimer;

	//~Begin UGameplayAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		EndTimer = System::SetTimer(this, n"FinishTransition", Math::Max(Duration, 0.01f), false);
	}

	UFUNCTION(BlueprintOverride)
	void OnEndAbility(bool bWasCancelled)
	{
		System::ClearAndInvalidateTimerHandle(EndTimer);
	}
	//~End UGameplayAbility Interface

	UFUNCTION()
	private void FinishTransition()
	{
		EndAbility();
	}
}
