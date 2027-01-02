#pragma once

#include "Abilities/Ability_AttractOrb.h"

#include "GameplayAbility_GojoBlue.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/**
 * 苍（右键）：蓄力期间手上的吸引球随蓄力变大并吸引周围 Pawn，松手后脱手进入操控阶段（见 AGojoAttractOrb）。
 *
 * 操控阶段技能保持激活，左键推远、右键拉近、左 Ctrl 取消并销毁球，吸引球到时或被红球引爆销毁即结束技能。
 */
UCLASS(MinimalAPI)
class UGameplayAbility_GojoBlue : public UAbility_AttractOrb
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_GojoBlue(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
};

#undef UE_API
