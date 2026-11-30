#pragma once

#include "Abilities/YanTechniqueAbility.h"
#include "AS_RestoreBurnout.generated.h"


/** 在 ASC 中代表一次修复机会，由术式组件授予和收回。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEABILITY_API UAS_RestoreBurnout : public UYanTechniqueAbility
{
	GENERATED_BODY()
};

