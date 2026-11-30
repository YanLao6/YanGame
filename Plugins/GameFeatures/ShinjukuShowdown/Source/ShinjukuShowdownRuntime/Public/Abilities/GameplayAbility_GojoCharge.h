#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "GameplayAbility_GojoCharge.generated.h"


/** 蓝与赫共享的蓄力逻辑，具体 GE 由技能资产配置。 */
UCLASS(Abstract, Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_GojoCharge : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UGameplayAbility_GojoCharge();

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayEffect> ChargeEffectClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayEffect> ResetEffectClass;

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleToggle(float TimeWaited);

	FActiveGameplayEffectHandle ChargeEffect;
};

UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_UpBlue : public UGameplayAbility_GojoCharge
{
	GENERATED_BODY()
};

UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_UpRed : public UGameplayAbility_GojoCharge
{
	GENERATED_BODY()
};

