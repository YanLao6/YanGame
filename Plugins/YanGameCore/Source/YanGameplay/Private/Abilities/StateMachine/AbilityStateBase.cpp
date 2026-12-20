#include "Abilities/StateMachine/AbilityStateBase.h"

#include "Abilities/StateMachine/AbilityStateTransition.h"
#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "AbilitySystemComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbilityStateBase)

DEFINE_LOG_CATEGORY_STATIC(LogAbilityStateMachine, Log, All);

UAbilityStateBase::UAbilityStateBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
	bAutoCommitCooldownOnEnd = false;
}

void UAbilityStateBase::RegisterDefaultStateTrigger(const FGameplayTag& InStateTag)
{
	StateTag = InStateTag;
	if (!InStateTag.IsValid())
	{
		return;
	}

	SetAssetTags(FGameplayTagContainer(InStateTag));
	const bool bAlreadyRegistered = AbilityTriggers.ContainsByPredicate([&InStateTag](const FAbilityTriggerData& Entry)
	{
		return Entry.TriggerTag == InStateTag && Entry.TriggerSource == EGameplayAbilityTriggerSource::GameplayEvent;
	});
	if (!bAlreadyRegistered)
	{
		FAbilityTriggerData TriggerData;
		TriggerData.TriggerTag = InStateTag;
		TriggerData.TriggerSource = EGameplayAbilityTriggerSource::GameplayEvent;
		AbilityTriggers.Add(TriggerData);
	}
}

void UAbilityStateBase::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	bStateEntered = false;
	bStateExited = false;
	bIsTransitioning = false;
	bEndedBySession = false;
	ActiveSession.Reset();
	ActiveLocalEffectHandles.Reset();

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	if (!bRequiresActiveSession)
	{
		return;
	}

	AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	UInteractionSessionComponent* Session = UInteractionSessionComponent::Find(Avatar);
	if (!IsValid(Session) || !Session->IsSessionActive())
	{
		UE_LOGF(LogAbilityStateMachine, Warning,
			"UAbilityStateBase::ActivateAbility rejected without active session. State=%ls Avatar=%ls",
			*StateTag.ToString(), *GetNameSafe(Avatar));
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	ActiveSession = Session;
	Session->RegisterActiveState(this);

	FAbilityStateTransitionPayload InitialPayload;
	if (!Session->ConsumePendingTransitionPayload(StateTag, InitialPayload))
	{
		InitialPayload.TargetActor = (TriggerEventData && TriggerEventData->Target)
			? const_cast<AActor*>(TriggerEventData->Target.Get())
			: Session->GetVictim();
	}
	else if (!InitialPayload.TargetActor)
	{
		InitialPayload.TargetActor = Session->GetVictim();
	}

	ApplyStateLocalEffects();
	bStateEntered = true;
	OnStateEnter(Session, InitialPayload);

	if (IsActive() && !bIsTransitioning && Session->IsSessionActive())
	{
		EnterStateTransitions(Session);
	}
}

void UAbilityStateBase::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const bool bReplicateEndAbility, const bool bWasCancelled)
{
	UInteractionSessionComponent* Session = ActiveSession.Get();
	const bool bShouldAbortSession = bRequiresActiveSession && bWasCancelled && !bIsTransitioning && !bEndedBySession
		&& IsValid(Session) && Session->IsSessionActive();

	if (bStateEntered && !bStateExited)
	{
		ExitCurrentStateInternal(bWasCancelled, bIsTransitioning);
	}
	else
	{
		RemoveStateLocalEffects();
		if (IsValid(Session))
		{
			Session->UnregisterActiveState(this);
		}
	}

	ActiveSession.Reset();

	if (bShouldAbortSession)
	{
		Session->AbortSession(TEXT("StateAbilityCancelled"));
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UAbilityStateBase::TickState(const float DeltaTime)
{
	UInteractionSessionComponent* Session = ActiveSession.Get();
	if (!IsActive() || bIsTransitioning || !IsValid(Session) || !Session->IsSessionActive())
	{
		return;
	}

	OnStateTick(Session, DeltaTime);
	if (!IsActive() || bIsTransitioning || !Session->IsSessionActive())
	{
		return;
	}

	for (const TObjectPtr<UAbilityStateTransition>& Transition : Transitions)
	{
		if (!IsValid(Transition))
		{
			continue;
		}

		const FAbilityStateTransitionResult Result = Transition->Evaluate(this, Session, DeltaTime);
		if (Result.bShouldTransition && Result.NextStateTag.IsValid())
		{
			if (RequestTransitionFrom(Transition, Result.NextStateTag, Result.Payload))
			{
				return;
			}
			if (!IsActive() || bIsTransitioning || !Session->IsSessionActive())
			{
				return;
			}
		}
	}
}

bool UAbilityStateBase::RequestTransitionFrom(const UAbilityStateTransition* Transition, FGameplayTag NextStateTag, FAbilityStateTransitionPayload Payload)
{
	if (!IsActive() || bIsTransitioning || !NextStateTag.IsValid())
	{
		return false;
	}

	if (!HandleTransitionRequested(Transition, NextStateTag, Payload))
	{
		return false;
	}

	return TransitionToState(NextStateTag, Payload);
}

bool UAbilityStateBase::TransitionToState(const FGameplayTag& NextStateTag, const FAbilityStateTransitionPayload& Payload)
{
	if (!IsActive() || bIsTransitioning || !NextStateTag.IsValid())
	{
		return false;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	UInteractionSessionComponent* Session = ActiveSession.IsValid() ? ActiveSession.Get() : UInteractionSessionComponent::Find(Avatar);
	if (!IsValid(Avatar) || !IsValid(ASC) || !IsValid(Session) || !Session->IsSessionActive())
	{
		UE_LOGF(LogAbilityStateMachine, Warning,
			"UAbilityStateBase::TransitionToState failed: invalid Avatar/ASC/Session. From=%ls To=%ls",
			*StateTag.ToString(), *NextStateTag.ToString());
		return false;
	}

	bIsTransitioning = true;
	ActiveSession = Session;
	Session->MarkTransitionPending(true);
	Session->SetPendingTransitionPayload(NextStateTag, Payload);

	// 在激活下一状态前完成本状态退出与解绑，保持会话级共享 GE、标签与视角覆写全程不断档。
	if (bStateEntered && !bStateExited)
	{
		ExitCurrentStateInternal(/*bWasCancelled=*/false, /*bIsTransitioningOut=*/true);
	}
	else
	{
		Session->UnregisterActiveState(this);
	}

	FGameplayEventData EventData;
	EventData.EventTag = NextStateTag;
	EventData.Instigator = Avatar;
	EventData.Target = Payload.TargetActor ? Payload.TargetActor.Get() : Session->GetVictim();

	const int32 ActivatedCount = ASC->HandleGameplayEvent(NextStateTag, &EventData);
	Session->MarkTransitionPending(false);

	if (ActivatedCount <= 0)
	{
		UE_LOGF(LogAbilityStateMachine, Error,
			"UAbilityStateBase::TransitionToState failed to activate next state. From=%ls To=%ls Avatar=%ls",
			*StateTag.ToString(), *NextStateTag.ToString(), *GetNameSafe(Avatar));
		Session->AbortSession(TEXT("TransitionActivationFailed"));
		if (IsActive())
		{
			EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		}
		return false;
	}

	UE_LOGF(LogAbilityStateMachine, Log,
		"UAbilityStateBase::TransitionToState succeeded. From=%ls To=%ls",
		*StateTag.ToString(), *NextStateTag.ToString());

	if (IsActive())
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
	}
	return true;
}

void UAbilityStateBase::FinishSession(const bool bWasAborted, const TCHAR* Reason)
{
	if (bEndedBySession)
	{
		return;
	}

	bEndedBySession = true;
	UInteractionSessionComponent* Session = ActiveSession.Get();

	if (bStateEntered && !bStateExited)
	{
		ExitCurrentStateInternal(bWasAborted, /*bIsTransitioningOut=*/false);
	}

	if (IsValid(Session) && Session->IsSessionActive())
	{
		Session->FinishSession(bWasAborted, Reason);
	}

	if (IsActive())
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), bWasAborted);
	}
}

void UAbilityStateBase::HandleSessionAborted()
{
	if (bEndedBySession)
	{
		return;
	}

	bEndedBySession = true;
	if (bStateEntered && !bStateExited)
	{
		ExitCurrentStateInternal(/*bWasCancelled=*/true, /*bIsTransitioningOut=*/false);
	}

	if (IsActive())
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
	}
}

void UAbilityStateBase::OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload)
{
}

void UAbilityStateBase::OnStateTick(UInteractionSessionComponent* Session, const float DeltaTime)
{
}

void UAbilityStateBase::OnStateExit(UInteractionSessionComponent* Session, const bool bWasCancelled, const bool bIsTransitioningOut)
{
}

bool UAbilityStateBase::HandleTransitionRequested(const UAbilityStateTransition* Transition, FGameplayTag& InOutNextStateTag, FAbilityStateTransitionPayload& InOutPayload)
{
	return true;
}

void UAbilityStateBase::EnterStateTransitions(UInteractionSessionComponent* Session)
{
	for (const TObjectPtr<UAbilityStateTransition>& Transition : Transitions)
	{
		if (IsValid(Transition))
		{
			Transition->OnStateEnter(this, Session);
		}
	}
}

void UAbilityStateBase::ExitStateTransitions(UInteractionSessionComponent* Session)
{
	for (const TObjectPtr<UAbilityStateTransition>& Transition : Transitions)
	{
		if (IsValid(Transition))
		{
			Transition->OnStateExit(this, Session);
		}
	}
}

void UAbilityStateBase::ApplyStateLocalEffects()
{
	if (StateLocalEffects.IsEmpty())
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	if (!IsValid(ASC))
	{
		return;
	}

	for (const TSubclassOf<UGameplayEffect>& EffectClass : StateLocalEffects)
	{
		if (!EffectClass)
		{
			continue;
		}
		FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
		Context.AddSourceObject(this);
		const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(EffectClass, 1.0f, Context);
		if (Spec.IsValid())
		{
			const FActiveGameplayEffectHandle Handle = ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data);
			if (Handle.IsValid())
			{
				ActiveLocalEffectHandles.Add(Handle);
			}
		}
	}
}

void UAbilityStateBase::RemoveStateLocalEffects()
{
	if (ActiveLocalEffectHandles.IsEmpty())
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	if (IsValid(ASC))
	{
		for (const FActiveGameplayEffectHandle& Handle : ActiveLocalEffectHandles)
		{
			if (Handle.IsValid())
			{
				ASC->RemoveActiveGameplayEffect(Handle);
			}
		}
	}
	ActiveLocalEffectHandles.Reset();
}

void UAbilityStateBase::ExitCurrentStateInternal(const bool bWasCancelled, const bool bIsTransitioningOut)
{
	if (bStateExited)
	{
		return;
	}
	bStateExited = true;

	UInteractionSessionComponent* Session = ActiveSession.Get();
	ExitStateTransitions(Session);
	OnStateExit(Session, bWasCancelled, bIsTransitioningOut);
	RemoveStateLocalEffects();

	if (IsValid(Session))
	{
		Session->UnregisterActiveState(this);
	}
}
