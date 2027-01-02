#include "Abilities/GameplayAbility_GojoBlue.h"

#include "Actor/GojoAttractOrb.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_GojoBlue)

UGameplayAbility_GojoBlue::UGameplayAbility_GojoBlue(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	OrbSocket = TEXT("weapon_r");
	OrbClass = AGojoAttractOrb::StaticClass();
	ControlDurationByCharge = FVector2D(3.0f, 20.0f);
}
