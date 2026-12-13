// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameplayAbilities/ModularGameplayAbility.h"

#include "YanGameplayAbility.generated.h"

#define UE_API YANGAMEABILITY_API

/**
 * 项目技能基类，为 AngelScript 子类提供统一的激活流程钩子。
 *
 * 与 GAS 默认流程的差别：cost 在激活时扣除，冷却则推迟到技能结束时才施加。
 * 因此子类可在 ActivateAbility 中做前置判断，不满足时直接 EndAbility——
 * 那次结束早于冷却标记建立，不会进入冷却。对按住型技能而言，
 * 冷却从松手起算也比从按下起算更符合手感。
 */
UCLASS(MinimalAPI)
class UYanGameplayAbility : public UModularGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UYanGameplayAbility(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void InputReleased(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) override;
	UE_API virtual bool CommitAbilityCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, FGameplayTagContainer* OptionalRelevantTags = nullptr) override;
	UE_API virtual bool CommitAbilityCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, bool ForceCooldown, FGameplayTagContainer* OptionalRelevantTags = nullptr) override;
	UE_API virtual bool CheckCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	UE_API virtual bool CheckCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	UE_API virtual void ApplyCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo) const override;
	UE_API virtual void ApplyCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo) const override;
	//~End UGameplayAbility Interface

	/** 输入松开时转发，子类通常在此调用 K2_EndAbility()。 */
	UFUNCTION(BlueprintNativeEvent, Category = Ability)
	UE_API void K2_InputReleased();

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual void PreActivate(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, FOnGameplayAbilityEnded::FDelegate* OnGameplayAbilityEndedDelegate, const FGameplayEventData* TriggerEventData = nullptr) override;
	UE_API virtual bool CommitCheck(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, FGameplayTagContainer* OptionalRelevantTags = nullptr) override;
	//~End UGameplayAbility Interface

	/** 是否在技能结束时自动施加默认冷却；需等异步选人或命中后再显式 CommitAbility 的子类应设为 false。 */
	bool bAutoCommitCooldownOnEnd = true;

public:
	bool ShouldAutoCommitCooldownOnEnd() const { return bAutoCommitCooldownOnEnd; }

private:
	bool bCooldownPendingOnEnd = false;
	bool bCheckingCommit = false;
	mutable bool bCostApplied = false;
	mutable bool bCooldownApplied = false;
};

#undef UE_API
