#include "Abilities/Ability_ColorCharge.h"
#include "Attributes/ColorPigmentSet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Ability_ColorCharge)

bool UAbility_ColorCharge::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}
	return CanChargeForAvatar(ActorInfo->AvatarActor.Get());
}

bool UAbility_ColorCharge::CanChargeForAvatar(const AActor* Avatar)
{
	const UColorPigmentSet* PigmentSet = UColorPigmentSet::FindForActor(Avatar);
	return PigmentSet && PigmentSet->GetLayers().IsEmpty();
}
