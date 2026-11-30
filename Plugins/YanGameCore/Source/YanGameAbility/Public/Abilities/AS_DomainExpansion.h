#pragma once

#include "Abilities/YanTechniqueAbility.h"
#include "AS_DomainExpansion.generated.h"


UCLASS(BlueprintType, Blueprintable)
class YANGAMEABILITY_API UAS_DomainExpansion : public UYanTechniqueAbility
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Domain")
	float Duration = 10.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Domain", meta = (Categories = "Ability.CursedTechnique"))
	FGameplayTagContainer BurnoutTagsOnEnd;

	/** 领域开启后的蓝图扩展点。 */
	UFUNCTION(BlueprintNativeEvent, Category = "Domain")
	void OnDomainOpened();
	virtual void OnDomainOpened_Implementation();

	/** 领域关闭后的蓝图扩展点。 */
	UFUNCTION(BlueprintNativeEvent, Category = "Domain")
	void OnDomainClosed(bool bWasCancelled);
	virtual void OnDomainClosed_Implementation(bool bWasCancelled);

protected:
	//~Begin UGameplayAbility Interface
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	//~End UGameplayAbility Interface

private:
	UFUNCTION()
	void HandleDurationElapsed();

	void HandleDomainEnded(const FAbilityEndedData& EndedData);
};

