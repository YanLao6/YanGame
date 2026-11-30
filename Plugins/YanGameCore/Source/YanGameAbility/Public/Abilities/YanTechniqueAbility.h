#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "YanTechniqueAbility.generated.h"


UCLASS(BlueprintType, Blueprintable)
class YANGAMEABILITY_API UYanTechniqueAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Technique", meta = (Categories = "Ability.CursedTechnique"))
	FGameplayTag TechniqueTag;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Technique")
	FText DisplayName;
};

