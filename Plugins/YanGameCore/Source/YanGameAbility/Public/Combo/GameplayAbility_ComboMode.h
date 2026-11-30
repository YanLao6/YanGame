#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "GameplayAbility_ComboMode.generated.h"

#define UE_API YANGAMEABILITY_API

/** 单招能力；动画和伤害由脚本或配置实现，生命周期由连招组件协调。 */
UCLASS(MinimalAPI, Abstract, Blueprintable)
class UGameplayAbility_ComboMode : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_ComboMode();

	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	//~End UGameplayAbility Interface
};

#undef UE_API
