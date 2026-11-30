#include "Executions/EC_CursedEnergyHealing.h"

#include "AbilitySystemComponent.h"
#include "GameplayEffectTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EC_CursedEnergyHealing)

void UEC_CursedEnergyHealing::Execute_Implementation(const FGameplayEffectCustomExecutionParameters& ExecutionParams, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const
{
	const UAbilitySystemComponent* TargetASC = ExecutionParams.GetTargetAbilitySystemComponent();
	if (!TargetASC || !CursedEnergyAttribute.IsValid() || !CursedEnergyCostAttribute.IsValid() || !HealingAttribute.IsValid())
	{
		return;
	}

	bool bFound = false;
	const float CurrentCursedEnergy = TargetASC->GetGameplayAttributeValue(CursedEnergyAttribute, bFound);
	if (!bFound || CurrentCursedEnergy < MinimumCursedEnergy)
	{
		return;
	}

	const float Amount = FMath::Min(CursedEnergyPerExecution, CurrentCursedEnergy);
	if (Amount > 0.0f)
	{
		OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(CursedEnergyCostAttribute, EGameplayModOp::AddBase, Amount));
		OutExecutionOutput.AddOutputModifier(FGameplayModifierEvaluatedData(HealingAttribute, EGameplayModOp::AddBase, Amount));
	}
}
