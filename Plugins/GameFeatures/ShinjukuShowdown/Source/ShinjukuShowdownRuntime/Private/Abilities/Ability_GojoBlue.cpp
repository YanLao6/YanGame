#include "Abilities/Ability_GojoBlue.h"

#include "Actor/AttractorGojoBlue.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Ability_GojoBlue)

UAbility_GojoBlue::UAbility_GojoBlue(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	OrbClass = AAttractorGojoBlue::StaticClass();
	OrbSocket = TEXT("weapon_r");
}
