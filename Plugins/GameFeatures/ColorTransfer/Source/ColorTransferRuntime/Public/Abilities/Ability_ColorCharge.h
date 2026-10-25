#pragma once

#include "Abilities/Ability_Charge.h"
#include "Ability_ColorCharge.generated.h"

#define UE_API COLORTRANSFERRUNTIME_API

/** 颜色玩法蓄力入口：身上有外来颜料时禁止激活。 */
UCLASS(Abstract, MinimalAPI)
class UAbility_ColorCharge : public UAbility_Charge
{
	GENERATED_BODY()

public:
	/** 颜色蓄力的公共激活规则，供不同蓄力流程复用。 */
	static UE_API bool CanChargeForAvatar(const AActor* Avatar);

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const override;
	//~End UGameplayAbility Interface
};

#undef UE_API
