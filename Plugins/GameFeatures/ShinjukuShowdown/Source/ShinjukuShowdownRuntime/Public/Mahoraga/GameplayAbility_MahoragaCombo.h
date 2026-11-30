#pragma once

#include "Combo/GameplayAbility_ComboMode.h"
#include "Combo/GameplayAbility_ComboTransition.h"
#include "TimerManager.h"
#include "GameplayAbility_MahoragaCombo.generated.h"


class AMahoraga;
class UAnimMontage;

/** 在配置的命中时刻结算 GE，并在恢复段打开连招窗口。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_MahoragaStrike : public UGameplayAbility_ComboMode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	TSubclassOf<UGameplayEffect> DamageEffect;

	UPROPERTY(EditDefaultsOnly, Category = "Attack")
	TObjectPtr<UAnimMontage> Montage;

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

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	void ApplyHit();
	void OpenWindow();
	void FinishStrike();

	TWeakObjectPtr<AMahoraga> Pawn;
	FTimerHandle HitTimer;
	FTimerHandle WindowTimer;
	FTimerHandle EndTimer;
};

/** 可配置的短接续；正常结束后由连招组件启动后继招式。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_MahoragaTransition : public UGameplayAbility_ComboTransition
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Combo")
	float Duration = 0.06f;

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	void FinishTransition();

	FTimerHandle EndTimer;
};

