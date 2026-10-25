#pragma once

#include "Abilities/Ability_AttractOrb.h"

#include "Ability_BlueAttractOrb.generated.h"

#define UE_API COLORTRANSFERRUNTIME_API

/**
 * 蓝方右键：蓄力期间手上的吸引球随蓄力变大并吸引周围 Pawn，松手后脱手进入操控阶段（见 AColorAttractOrb）。
 *
 * 操控阶段技能保持激活并屏蔽左键射线，吸引球到时销毁即结束技能；施法者仍可自由移动。
 * 吸引球在任何阶段被外部销毁（如被红球引爆）都会结束技能。
 */
UCLASS(MinimalAPI)
class UAbility_BlueAttractOrb : public UAbility_AttractOrb
{
	GENERATED_BODY()

public:
	UE_API explicit UAbility_BlueAttractOrb(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	//~Begin UAbility_AttractOrb Interface
	UE_API virtual void OnChargeReleased(float ChargeSeconds) override;
	//~End UAbility_AttractOrb Interface

	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const override;
	//~End UGameplayAbility Interface

private:
	// 左键射线屏蔽标签是本地 Loose Tag，各端各自增减
	bool bBlockingColorShot = false;
};

#undef UE_API
