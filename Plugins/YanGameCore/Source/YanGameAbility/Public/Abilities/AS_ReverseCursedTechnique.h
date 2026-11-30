#pragma once

#include "Abilities/YanTechniqueAbility.h"
#include "AS_ReverseCursedTechnique.generated.h"


UCLASS(BlueprintType, Blueprintable)
class YANGAMEABILITY_API UAS_ReverseCursedTechnique : public UYanTechniqueAbility
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Reverse")
	TSubclassOf<UGameplayEffect> ChannelEffectClass;

	UPROPERTY(EditDefaultsOnly, Category = "Reverse")
	FGameplayAttribute CursedEnergyAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Reverse")
	float MinimumCursedEnergy = 1.0f;

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleStopRequested(FGameplayEventData Payload);

	UFUNCTION()
	void HandleCursedEnergyDepleted(bool bMatchesComparison, float CurrentValue);

	void RemoveChannelEffect(const FAbilityEndedData& EndedData);

	FActiveGameplayEffectHandle ChannelEffectHandle;
};

