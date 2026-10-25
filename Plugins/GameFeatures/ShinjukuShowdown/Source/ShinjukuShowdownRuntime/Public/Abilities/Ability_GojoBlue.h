#pragma once

#include "Abilities/Ability_AttractOrb.h"
#include "Ability_GojoBlue.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 苍：手持蓄力，松手后以左右键推拉，左 Ctrl 解除操控。 */
UCLASS(MinimalAPI)
class UAbility_GojoBlue : public UAbility_AttractOrb
{
	GENERATED_BODY()

public:
	UE_API explicit UAbility_GojoBlue(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
};

#undef UE_API
