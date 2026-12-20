#include "Abilities/StateMachine/AbilityStateTransition.h"

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbilityStateTransition)

void UAbilityStateTransition::OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	CachedOwnerState = OwnerState;
	CachedSession = Session;
}

void UAbilityStateTransition::OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	CachedOwnerState.Reset();
	CachedSession.Reset();
}

FAbilityStateTransitionResult UAbilityStateTransition::Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, const float DeltaTime)
{
	return FAbilityStateTransitionResult::NoTransition();
}

bool UAbilityStateTransition::RequestTransition(const FGameplayTag& NextStateTag, const FAbilityStateTransitionPayload& Payload)
{
	UAbilityStateBase* OwnerState = CachedOwnerState.Get();
	if (!IsValid(OwnerState) || !OwnerState->IsActive() || OwnerState->IsTransitioning() || !NextStateTag.IsValid())
	{
		return false;
	}

	return OwnerState->RequestTransitionFrom(this, NextStateTag, Payload);
}

void UAbilityTransition_Timeout::OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	Super::OnStateEnter(OwnerState, Session);
	AccumulatedSeconds = 0.0;
	const UWorld* World = IsValid(Session) ? Session->GetWorld() : (IsValid(OwnerState) ? OwnerState->GetWorld() : nullptr);
	EnterWorldTime = World ? World->GetTimeSeconds() : 0.0;
}

void UAbilityTransition_Timeout::OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	AccumulatedSeconds = 0.0;
	EnterWorldTime = 0.0;
	Super::OnStateExit(OwnerState, Session);
}

FAbilityStateTransitionResult UAbilityTransition_Timeout::Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, const float DeltaTime)
{
	if (!NextStateTag.IsValid())
	{
		return FAbilityStateTransitionResult::NoTransition();
	}

	AccumulatedSeconds += FMath::Max(0.0, static_cast<double>(DeltaTime));
	double ElapsedSeconds = AccumulatedSeconds;
	if (const UWorld* World = IsValid(Session) ? Session->GetWorld() : nullptr)
	{
		ElapsedSeconds = FMath::Max(ElapsedSeconds, World->GetTimeSeconds() - EnterWorldTime);
	}

	if (ElapsedSeconds >= static_cast<double>(FMath::Max(DurationSeconds, 0.01f)))
	{
		FAbilityStateTransitionPayload Payload;
		Payload.TargetActor = IsValid(Session) ? Session->GetVictim() : nullptr;
		Payload.ReasonTag = ReasonTag;
		return FAbilityStateTransitionResult::TransitionTo(NextStateTag, Payload);
	}

	return FAbilityStateTransitionResult::NoTransition();
}

void UAbilityTransition_InputRelease::OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	Super::OnStateEnter(OwnerState, Session);

	if (InputReleasedDelegateHandle.IsValid() && IsValid(Session))
	{
		Session->OnSessionInputReleased.Remove(InputReleasedDelegateHandle);
		InputReleasedDelegateHandle.Reset();
	}

	if (IsValid(Session))
	{
		InputReleasedDelegateHandle = Session->OnSessionInputReleased.AddUObject(this, &ThisClass::HandleSessionInputReleased);
	}
}

void UAbilityTransition_InputRelease::OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	if (InputReleasedDelegateHandle.IsValid())
	{
		if (UInteractionSessionComponent* TargetSession = IsValid(Session) ? Session : GetSession())
		{
			TargetSession->OnSessionInputReleased.Remove(InputReleasedDelegateHandle);
		}
		InputReleasedDelegateHandle.Reset();
	}

	Super::OnStateExit(OwnerState, Session);
}

FAbilityStateTransitionResult UAbilityTransition_InputRelease::Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, const float DeltaTime)
{
	if (bTriggerImmediatelyIfAlreadyReleased && NextStateTag.IsValid() && IsValid(Session) && Session->HasInputBeenReleased())
	{
		FAbilityStateTransitionPayload Payload;
		Payload.TargetActor = Session->GetVictim();
		Payload.ReasonTag = ReasonTag;
		return FAbilityStateTransitionResult::TransitionTo(NextStateTag, Payload);
	}

	return FAbilityStateTransitionResult::NoTransition();
}

void UAbilityTransition_InputRelease::HandleSessionInputReleased()
{
	if (!NextStateTag.IsValid())
	{
		return;
	}

	FAbilityStateTransitionPayload Payload;
	if (const UInteractionSessionComponent* Session = GetSession())
	{
		Payload.TargetActor = Session->GetVictim();
	}
	Payload.ReasonTag = ReasonTag;
	RequestTransition(NextStateTag, Payload);
}
