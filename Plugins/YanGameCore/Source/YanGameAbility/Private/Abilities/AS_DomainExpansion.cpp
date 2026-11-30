#include "Abilities/AS_DomainExpansion.h"

#include "Abilities/Tasks/AbilityTask_WaitDelay.h"
#include "Components/YanTechniqueComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AS_DomainExpansion)

void UAS_DomainExpansion::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (bHasBlueprintActivate || bHasBlueprintActivateFromEvent)
	{
		Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
		return;
	}

	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
		return;
	}
	if (!IsActive())
	{
		return;
	}

	OnGameplayAbilityEndedWithData.AddUObject(this, &ThisClass::HandleDomainEnded);
	OnDomainOpened();
	if (!IsActive())
	{
		return;
	}
	if (Duration <= 0.0f)
	{
		HandleDurationElapsed();
		return;
	}

	UAbilityTask_WaitDelay* DurationTask = UAbilityTask_WaitDelay::WaitDelay(this, Duration);
	DurationTask->OnFinish.AddDynamic(this, &ThisClass::HandleDurationElapsed);
	DurationTask->ReadyForActivation();
}

void UAS_DomainExpansion::HandleDurationElapsed()
{
	K2_EndAbility();
}

void UAS_DomainExpansion::HandleDomainEnded(const FAbilityEndedData& EndedData)
{
	OnDomainClosed(EndedData.bWasCancelled);
	if (UYanTechniqueComponent* TechniqueComp = UYanTechniqueComponent::Get(GetAvatarActorFromActorInfo()))
	{
		TechniqueComp->ScheduleBurnout(BurnoutTagsOnEnd);
	}
}

void UAS_DomainExpansion::OnDomainOpened_Implementation()
{
}

void UAS_DomainExpansion::OnDomainClosed_Implementation(bool bWasCancelled)
{
}
