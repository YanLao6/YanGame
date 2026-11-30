#include "Abilities/AS_ReverseCursedTechnique.h"

#include "Abilities/Tasks/AbilityTask_WaitAttributeChangeThreshold.h"
#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"
#include "AbilitySystemComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AS_ReverseCursedTechnique)

void UAS_ReverseCursedTechnique::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (bHasBlueprintActivate || bHasBlueprintActivateFromEvent)
	{
		Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
		return;
	}

	const FGameplayTag ToggleTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Event.Technique.Toggle")));
	UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	if (!ASC || !ChannelEffectClass || !ToggleTag.IsValid() || !CursedEnergyAttribute.IsValid()
		|| !ASC->HasAttributeSetForAttribute(CursedEnergyAttribute) || !CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
		return;
	}
	if (!IsActive())
	{
		return;
	}

	const FActiveGameplayEffectHandle AppliedHandle = ApplyGameplayEffectToOwner(Handle, ActorInfo, ActivationInfo, ChannelEffectClass.GetDefaultObject(), 1.0f);
	if (!IsActive())
	{
		if (AppliedHandle.IsValid())
		{
			ASC->RemoveActiveGameplayEffect(AppliedHandle, 1);
		}
		return;
	}
	ChannelEffectHandle = AppliedHandle;
	OnGameplayAbilityEndedWithData.AddUObject(this, &ThisClass::RemoveChannelEffect);

	UAbilityTask_WaitGameplayEvent* StopTask = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, ToggleTag, nullptr, true, true);
	StopTask->EventReceived.AddDynamic(this, &ThisClass::HandleStopRequested);
	StopTask->ReadyForActivation();

	UAbilityTask_WaitAttributeChangeThreshold* EnergyTask = UAbilityTask_WaitAttributeChangeThreshold::WaitForAttributeChangeThreshold(
		this, CursedEnergyAttribute, EWaitAttributeChangeComparison::LessThanOrEqualTo, MinimumCursedEnergy, true);
	EnergyTask->OnChange.AddDynamic(this, &ThisClass::HandleCursedEnergyDepleted);
	EnergyTask->ReadyForActivation();
}

void UAS_ReverseCursedTechnique::HandleStopRequested(FGameplayEventData Payload)
{
	K2_EndAbility();
}

void UAS_ReverseCursedTechnique::HandleCursedEnergyDepleted(bool bMatchesComparison, float CurrentValue)
{
	if (bMatchesComparison)
	{
		K2_EndAbility();
	}
}

void UAS_ReverseCursedTechnique::RemoveChannelEffect(const FAbilityEndedData& EndedData)
{
	const FActiveGameplayEffectHandle AppliedHandle = ChannelEffectHandle;
	ChannelEffectHandle = FActiveGameplayEffectHandle();
	if (AppliedHandle.IsValid())
	{
		BP_RemoveGameplayEffectFromOwnerWithHandle(AppliedHandle, 1);
	}
}
