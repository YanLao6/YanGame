#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "GameplayTagContainer.h"

#include "GameplayAbility_SukunaTimeSlow.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UChaosDestructionProfile;

/**
 * 宿傩碎块时间暂停/慢动作开关能力。
 *
 * 按下技能键时在权威端切换 UChaosSlashDestructionSubsystem 的碎块局部时间缩放状态：
 * - 未激活时开启慢动作场，使全图（或配置半径内）所有已脱离及后续新切开的 Chaos 建筑碎块与二级碎屑进入极度慢动作悬空状态，
 *   同时保持世界全局时间流速与所有玩家正常行动及连斩不受阻塞；
 * - 再次按下技能键或到达配置持续时长后，统一恢复正常速度与满额重力砸落。
 */
UCLASS(MinimalAPI)
class UGameplayAbility_SukunaTimeSlow : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_SukunaTimeSlow(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(
		const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo,
		const FGameplayEventData* TriggerEventData) override;
	//~End UGameplayAbility Interface

protected:
	/** 可选的破坏配置覆写；留空时自动读取关卡 ASlashScarManager 绑定的配置资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation")
	TObjectPtr<UChaosDestructionProfile> DestructionProfileOverride;

	/** 开启碎块时间暂停/慢动作时触发的 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Effects")
	FGameplayTag TimeSlowStartCueTag;

	/** 提前解除碎块时间暂停/慢动作时触发的 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Effects")
	FGameplayTag TimeSlowEndCueTag;
};

#undef UE_API
