#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "Domain/DomainExpansionTypes.h"
#include "GameplayAbility_DomainExpansion.generated.h"


class UAudioComponent;
class UCameraShakeBase;
class UDomainExpansionComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class APlayerCameraManager;
class USoundBase;

/** 编排领域会话，由协调组件处理异步流送和返回。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_DomainExpansion : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UGameplayAbility_DomainExpansion();

	UPROPERTY(EditDefaultsOnly)
	FDomainExpansionSettings Domain;

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleSessionFinished(int32 FinishedSession);

	TWeakObjectPtr<UDomainExpansionComponent> Coordinator;
	int32 SessionId = 0;
};

/** GameState 承载的领域对抗，参与者由游戏事件给出。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_DomainAdversarial : public UGameplayAbility_DomainExpansion
{
	GENERATED_BODY()
};

/** 管理领域前摇登记及本地演出。 */
UCLASS(Blueprintable)
class SHINJUKUSHOWDOWNRUNTIME_API UGameplayAbility_PreDomainExpansion : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UGameplayAbility_PreDomainExpansion();

	UPROPERTY(EditDefaultsOnly)
	TSubclassOf<UGameplayEffect> PreparationEffect;

	UPROPERTY(EditDefaultsOnly)
	FGameplayTag HeroTag;

	UPROPERTY(EditDefaultsOnly)
	TSubclassOf<UGameplayAbility> ExpansionAbility;

	UPROPERTY(EditDefaultsOnly)
	float PreparationDuration = 3.0f;

	UPROPERTY(EditDefaultsOnly)
	TSubclassOf<UCameraShakeBase> CameraMotion;

	UPROPERTY(EditDefaultsOnly)
	TObjectPtr<UNiagaraSystem> PreparationVFX;

	UPROPERTY(EditDefaultsOnly)
	TObjectPtr<USoundBase> PreparationSound;

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleWindowElapsed();

	void WaitForWindow();

	FActiveGameplayEffectHandle PreparationHandle;
	TWeakObjectPtr<UDomainExpansionComponent> Coordinator;
	TWeakObjectPtr<APawn> Participant;
	TWeakObjectPtr<UNiagaraComponent> VFX;
	TWeakObjectPtr<UAudioComponent> Audio;
	TWeakObjectPtr<APlayerCameraManager> CameraManager;
	TWeakObjectPtr<UCameraShakeBase> CameraInstance;
	float Elapsed = 0.0f;
	bool bWindowElapsed = false;
	bool bRegistered = false;
};

