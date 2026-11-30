#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "GameplayAbility_SpawnBlue.generated.h"


class AMoverAttractionActor;

/** 读取蓄力快照并生成蓝，随后由独立能力接管操控。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_SpawnBlue : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UGameplayAbility_SpawnBlue();

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<AMoverAttractionActor> BlueActorClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FGameplayAttribute ChargeAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FGameplayAttribute MaximumChargeAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayEffect> ResetEffectClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayAbility> ChargeAbilityClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TSubclassOf<UGameplayAbility> ControlAbilityClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FGameplayTag ControlEventTag;

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleReleaseControl(float TimeWaited);

	UFUNCTION()
	void HandleBlueDestroyed(AActor* DestroyedActor);

	TWeakObjectPtr<AMoverAttractionActor> LaunchedBlue;
	FGameplayAbilitySpecHandle ControlHandle;
};

/** 维持一次服务器操控会话，结束时交还蓝的自主移动。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_StartControlBlue : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UGameplayAbility_StartControlBlue();

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleBlueDestroyed(AActor* DestroyedActor);

	TWeakObjectPtr<AMoverAttractionActor> ControlledBlue;
};

