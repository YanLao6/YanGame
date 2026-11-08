#include "Combo/GameplayAbility_ComboMode.h"

#include "Combo/ComboComponent.h"
#include "Combo/GameplayAbility_ComboTransition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_ComboMode)

UGameplayAbility_ComboMode::UGameplayAbility_ComboMode()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
	ActivationGroup = EModularAbilityActivationGroup::Exclusive_Replaceable;
}

bool UGameplayAbility_ComboMode::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	const AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	const UComboComponent* Combo = Avatar ? Avatar->FindComponentByClass<UComboComponent>() : nullptr;
	return Combo && Combo->IsRequestedAbility(Handle)
		&& Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags);
}
