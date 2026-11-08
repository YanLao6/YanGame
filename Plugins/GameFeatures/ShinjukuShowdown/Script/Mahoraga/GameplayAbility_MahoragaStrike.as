/** 可配置单招：在命中时刻施加 GE，在恢复段接收后继输入。 */
class UGameplayAbility_MahoragaStrike : UGameplayAbility_ComboMode
{
	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	TSubclassOf<UGameplayEffect> DamageEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	UAnimMontage Montage;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	float HitDelay = 0.15f;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	float WindowStart = 0.3f;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	float Duration = 0.65f;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	float Range = 180.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	float Radius = 80.0f;

	private AMahoraga Pawn;
	private FTimerHandle HitTimer;
	private FTimerHandle WindowTimer;
	private FTimerHandle EndTimer;

	//~Begin UGameplayAbility Interface
	UFUNCTION(BlueprintOverride)
	void ActivateAbility()
	{
		Pawn = Cast<AMahoraga>(GetAvatarActorFromActorInfo());
		if (!IsValid(Pawn))
		{
			EndAbility();
			return;
		}
		if (Montage != nullptr)
		{
			UAbilityTask_PlayMontageAndWait Task = AngelscriptAbilityTask::PlayMontageAndWait(this, n"Combo", Montage);
			Task.ReadyForActivation();
		}
		HitTimer = System::SetTimer(this, n"ApplyHit", Math::Max(HitDelay, 0.01f), false);
		WindowTimer = System::SetTimer(this, n"OpenWindow", Math::Max(WindowStart, HitDelay + 0.01f), false);
		EndTimer = System::SetTimer(this, n"FinishStrike", Math::Max(Duration, WindowStart + 0.01f), false);
	}

	UFUNCTION(BlueprintOverride)
	void OnEndAbility(bool bWasCancelled)
	{
		System::ClearAndInvalidateTimerHandle(HitTimer);
		System::ClearAndInvalidateTimerHandle(WindowTimer);
		System::ClearAndInvalidateTimerHandle(EndTimer);
		if (IsValid(Pawn))
		{
			Pawn.Combo.SetComboWindow(false);
		}
		Pawn = nullptr;
	}
	//~End UGameplayAbility Interface

	UFUNCTION()
	private void ApplyHit()
	{
		if (IsValid(Pawn))
		{
			Pawn.PerformMeleeAttack(DamageEffect, Range, Radius);
		}
	}

	UFUNCTION()
	private void OpenWindow()
	{
		if (IsValid(Pawn))
		{
			Pawn.Combo.SetComboWindow(true);
		}
	}

	UFUNCTION()
	private void FinishStrike()
	{
		EndAbility();
	}
}
