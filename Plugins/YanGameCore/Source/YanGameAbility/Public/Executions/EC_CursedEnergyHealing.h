#pragma once

#include "GameplayEffectExecutionCalculation.h"
#include "EC_CursedEnergyHealing.generated.h"


/** 周期 GameplayEffect 的单次咒力换血结算。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEABILITY_API UEC_CursedEnergyHealing : public UGameplayEffectExecutionCalculation
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "CursedEnergyHealing")
	FGameplayAttribute CursedEnergyAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "CursedEnergyHealing")
	FGameplayAttribute CursedEnergyCostAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "CursedEnergyHealing")
	FGameplayAttribute HealingAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "CursedEnergyHealing")
	float MinimumCursedEnergy = 0.0f;

	UPROPERTY(EditDefaultsOnly, Category = "CursedEnergyHealing", meta = (ClampMin = "0.0"))
	float CursedEnergyPerExecution = 1.0f;

	//~Begin UGameplayEffectExecutionCalculation Interface
	virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters& ExecutionParams, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const override;
	//~End UGameplayEffectExecutionCalculation Interface
};

