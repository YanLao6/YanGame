#pragma once

#include "Combo/GameplayAbility_ComboMode.h"
#include "GameplayAbility_ComboTransition.generated.h"

#define UE_API YANGAMEABILITY_API

/** 两招之间可选的 GAS 过渡能力；正常结束后才激活目标招式。 */
UCLASS(MinimalAPI, Abstract, Blueprintable)
class UGameplayAbility_ComboTransition : public UGameplayAbility_ComboMode
{
	GENERATED_BODY()
};

#undef UE_API
