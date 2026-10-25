#pragma once

#include "Abilities/Ability_Charge.h"
#include "Ability_AttractOrb.generated.h"

#define UE_API YANGAMEMOVER_API

class AMoverAttractionActor;

/** 手持蓄力后交给服务器操控，来源被销毁时结束技能。 */
UCLASS(Abstract, MinimalAPI)
class UAbility_AttractOrb : public UAbility_Charge
{
	GENERATED_BODY()

public:
	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	//~Begin UAbility_Charge Interface
	UE_API virtual void OnChargeReleased(float ChargeSeconds) override;
	//~End UAbility_Charge Interface

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Attraction")
	FVector2D ControlDurationByCharge = FVector2D(3.0f, 10.0f);

private:
	UFUNCTION()
	void HandleOrbDestroyed(AActor* DestroyedActor);

	TWeakObjectPtr<AMoverAttractionActor> LaunchedOrb;
};

#undef UE_API
