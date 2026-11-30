#include "Abilities/GameplayAbility_GojoCharge.h"

#include "Abilities/Tasks/AbilityTask_WaitInputPress.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_GojoCharge)

UGameplayAbility_GojoCharge::UGameplayAbility_GojoCharge()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
}

void UGameplayAbility_GojoCharge::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	AActor* Avatar = GetAvatarActorFromActorInfo();
	if (!Avatar || !ChargeEffectClass || !ResetEffectClass)
	{
		K2_EndAbility();
		return;
	}

	if (Avatar->HasAuthority())
	{
		ChargeEffect = BP_ApplyGameplayEffectToOwner(ChargeEffectClass);
	}

	UAbilityTask_WaitInputPress* Task = UAbilityTask_WaitInputPress::WaitInputPress(this, false);
	Task->OnPress.AddDynamic(this, &ThisClass::HandleToggle);
	Task->ReadyForActivation();
}

void UGameplayAbility_GojoCharge::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		TGuardValue<bool> EndingGuard(bIsAbilityEnding, true);
		const AActor* Avatar = GetAvatarActorFromActorInfo();
		if (Avatar && Avatar->HasAuthority())
		{
			if (ChargeEffect.IsValid())
			{
				const FActiveGameplayEffectHandle EffectToRemove = ChargeEffect;
				ChargeEffect.Invalidate();
				BP_RemoveGameplayEffectFromOwnerWithHandle(EffectToRemove);
			}
			if (ResetEffectClass)
			{
				BP_ApplyGameplayEffectToOwner(ResetEffectClass);
			}
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_GojoCharge::HandleToggle(float)
{
	K2_EndAbility();
}
