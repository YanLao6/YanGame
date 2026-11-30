#include "QuickBarInputAbilities.h"

#include "Abilities/Tasks/AbilityTask_WaitGameplayEvent.h"
#include "AbilitySystemComponent.h"
#include "Equipment/QuickBarComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Containers/UnrealString.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(QuickBarInputAbilities)

void UQuickBarInputAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData*)
{
	// 原输入技能显式提交一次，不走父类额外的提交路径。
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	const FGameplayTag EventTag = GetInputEventTag();
	UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo();
	if (ASC && EventTag.IsValid())
	{
		FGameplayEventData Payload;
		Payload.EventTag = EventTag;
		ASC->HandleGameplayEvent(EventTag, &Payload);
	}

	EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}

UQuickBarCycleForwardAbility::UQuickBarCycleForwardAbility()
	: CycleForwardEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.CycleForward")))
{
}

UQuickBarCycleBackwardAbility::UQuickBarCycleBackwardAbility()
	: CycleBackwardEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.CycleBackward")))
{
}

UQuickBarSetSlotAbility::UQuickBarSetSlotAbility()
	: SetSlotEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.SetSlot.0")))
{
}

UQuickBarInputHostAbility::UQuickBarInputHostAbility()
	: SetSlotEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.SetSlot")))
	, CycleForwardEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.CycleForward")))
	, CycleBackwardEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.CycleBackward")))
{
}

void UQuickBarInputHostAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	if (SetSlotEventTag.IsValid())
	{
		UAbilityTask_WaitGameplayEvent* Task = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, SetSlotEventTag, nullptr, false, false);
		Task->EventReceived.AddDynamic(this, &ThisClass::HandleSetSlot);
		Task->ReadyForActivation();
	}
	if (CycleForwardEventTag.IsValid())
	{
		UAbilityTask_WaitGameplayEvent* Task = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, CycleForwardEventTag);
		Task->EventReceived.AddDynamic(this, &ThisClass::HandleCycleForward);
		Task->ReadyForActivation();
	}
	if (CycleBackwardEventTag.IsValid())
	{
		UAbilityTask_WaitGameplayEvent* Task = UAbilityTask_WaitGameplayEvent::WaitGameplayEvent(this, CycleBackwardEventTag);
		Task->EventReceived.AddDynamic(this, &ThisClass::HandleCycleBackward);
		Task->ReadyForActivation();
	}

	SlotsListener.Unregister();
	ActiveIndexListener.Unregister();
	if (UGameplayMessageSubsystem::HasInstance(this))
	{
		UGameplayMessageSubsystem& Router = UGameplayMessageSubsystem::Get(this);
		ActiveIndexListener = Router.RegisterListener(FGameplayTag::RequestGameplayTag(TEXT("EM.QuickBar.Message.ActiveIndexChanged")), this, &ThisClass::HandleActiveIndexChanged);
		SlotsListener = Router.RegisterListener(FGameplayTag::RequestGameplayTag(TEXT("EM.QuickBar.Message.SlotsChanged")), this, &ThisClass::HandleSlotsChanged);
	}
}

void UQuickBarInputHostAbility::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo))
	{
		SlotsListener.Unregister();
		ActiveIndexListener.Unregister();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UQuickBarInputHostAbility::HandleSetSlot(FGameplayEventData Payload)
{
	FString Parent;
	FString Leaf;
	int32 SlotIndex = INDEX_NONE;
	if (!Payload.EventTag.ToString().Split(TEXT("."), &Parent, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
		|| !Leaf.IsNumeric() || !LexTryParseString(SlotIndex, *Leaf) || SlotIndex < 0)
	{
		return;
	}

	if (UQuickBarComponent* QuickBar = GetQuickBar())
	{
		const TArray<UInventoryItemInstance*> Slots = QuickBar->GetSlots();
		if (Slots.IsValidIndex(SlotIndex) && Slots[SlotIndex])
		{
			QuickBar->SetActiveSlotIndex(SlotIndex);
		}
	}
}

void UQuickBarInputHostAbility::HandleCycleForward(FGameplayEventData)
{
	if (UQuickBarComponent* QuickBar = GetQuickBar())
	{
		QuickBar->CycleActiveSlotForward();
	}
}

void UQuickBarInputHostAbility::HandleCycleBackward(FGameplayEventData)
{
	if (UQuickBarComponent* QuickBar = GetQuickBar())
	{
		QuickBar->CycleActiveSlotBackward();
	}
}

void UQuickBarInputHostAbility::HandleActiveIndexChanged(FGameplayTag, const FQuickBarActiveIndexChangedMessage& Payload)
{
	const UQuickBarComponent* QuickBar = GetQuickBar();
	if (QuickBar && Payload.Owner == QuickBar->GetOwner() && Payload.ActiveIndex >= 0)
	{
		ActiveSlotHistory.RemoveSingle(Payload.ActiveIndex);
		ActiveSlotHistory.Add(Payload.ActiveIndex);
	}
}

void UQuickBarInputHostAbility::HandleSlotsChanged(FGameplayTag, const FQuickBarSlotsChangedMessage& Payload)
{
	UQuickBarComponent* QuickBar = GetQuickBar();
	if (!QuickBar || Payload.Owner != QuickBar->GetOwner() || QuickBar->GetActiveSlotItem())
	{
		return;
	}

	const TArray<UInventoryItemInstance*> Slots = QuickBar->GetSlots();
	for (int32 Index = ActiveSlotHistory.Num() - 1; Index >= 0; --Index)
	{
		const int32 SlotIndex = ActiveSlotHistory[Index];
		if (Slots.IsValidIndex(SlotIndex) && Slots[SlotIndex])
		{
			QuickBar->SetActiveSlotIndex(SlotIndex);
			return;
		}
	}
}

UQuickBarComponent* UQuickBarInputHostAbility::GetQuickBar() const
{
	const APawn* Pawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	return Controller ? Controller->FindComponentByClass<UQuickBarComponent>() : nullptr;
}
