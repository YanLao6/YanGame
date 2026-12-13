// Fill out your copyright notice in the Description page of Project Settings.

#include "Abilities/YanGameplayAbility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanGameplayAbility)

UYanGameplayAbility::UYanGameplayAbility(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UYanGameplayAbility::PreActivate(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, FOnGameplayAbilityEnded::FDelegate* OnGameplayAbilityEndedDelegate, const FGameplayEventData* TriggerEventData)
{
	if (IsInstantiated())
	{
		bCooldownPendingOnEnd = false;
		bCostApplied = false;
		bCooldownApplied = false;
	}
	Super::PreActivate(Handle, ActorInfo, ActivationInfo, OnGameplayAbilityEndedDelegate, TriggerEventData);
}

void UYanGameplayAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbilityCost(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	if (IsActive())
	{
		Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
		// 子类同步结束或关闭自动冷却时不启动默认冷却。
		bCooldownPendingOnEnd = bAutoCommitCooldownOnEnd && IsInstantiated() && IsActive() && !bCooldownApplied;
	}
}

void UYanGameplayAbility::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (bCooldownPendingOnEnd && ScopeLockCount == 0 && IsEndAbilityValid(Handle, ActorInfo))
	{
		bCooldownPendingOnEnd = false;
		CommitAbilityCooldown(Handle, ActorInfo, ActivationInfo, true);
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

bool UYanGameplayAbility::CommitAbilityCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, FGameplayTagContainer* OptionalRelevantTags)
{
	return (IsInstantiated() && bCostApplied) || Super::CommitAbilityCost(Handle, ActorInfo, ActivationInfo, OptionalRelevantTags);
}

bool UYanGameplayAbility::CommitAbilityCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, bool ForceCooldown, FGameplayTagContainer* OptionalRelevantTags)
{
	return (IsInstantiated() && bCooldownApplied) || Super::CommitAbilityCooldown(Handle, ActorInfo, ActivationInfo, ForceCooldown, OptionalRelevantTags);
}

bool UYanGameplayAbility::CommitCheck(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, FGameplayTagContainer* OptionalRelevantTags)
{
	// 完整提交只重新校验本次激活尚未结算的项目。
	TGuardValue<bool> CheckingCommit(bCheckingCommit, IsInstantiated());
	return Super::CommitCheck(Handle, ActorInfo, ActivationInfo, OptionalRelevantTags);
}

bool UYanGameplayAbility::CheckCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayTagContainer* OptionalRelevantTags) const
{
	return (bCheckingCommit && bCostApplied) || Super::CheckCost(Handle, ActorInfo, OptionalRelevantTags);
}

bool UYanGameplayAbility::CheckCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayTagContainer* OptionalRelevantTags) const
{
	return (bCheckingCommit && bCooldownApplied) || Super::CheckCooldown(Handle, ActorInfo, OptionalRelevantTags);
}

void UYanGameplayAbility::ApplyCost(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo) const
{
	if (IsInstantiated())
	{
		if (bCostApplied)
		{
			return;
		}
		bCostApplied = true;
	}
	Super::ApplyCost(Handle, ActorInfo, ActivationInfo);
}

void UYanGameplayAbility::ApplyCooldown(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo) const
{
	if (IsInstantiated())
	{
		if (bCooldownApplied)
		{
			return;
		}
		bCooldownApplied = true;
	}
	Super::ApplyCooldown(Handle, ActorInfo, ActivationInfo);
}

void UYanGameplayAbility::InputReleased(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo)
{
	Super::InputReleased(Handle, ActorInfo, ActivationInfo);
	K2_InputReleased();
}

void UYanGameplayAbility::K2_InputReleased_Implementation()
{
}
