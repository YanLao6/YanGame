#include "WheelInputAbilities.h"

#include "AbilitySystemComponent.h"
#include "CommonUIExtensions.h"
#include "Components/YanTechniqueComponent.h"
#include "Engine/World.h"
#include "EquipmentWidgets.h"
#include "GameFramework/PlayerController.h"
#include "QuickBarRequestComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WheelInputAbilities)

UWheelInputAbility::UWheelInputAbility()
	: WheelLayerTag(FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Game")))
{
}

void UWheelInputAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData*)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}
	if (IsLocallyControlled())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(HoldTimer, this, &ThisClass::OpenWheel, FMath::Max(HoldThreshold, UE_SMALL_NUMBER), false);
		}
	}
}

void UWheelInputAbility::InputReleased(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo)
{
	Super::InputReleased(Handle, ActorInfo, ActivationInfo);
	if (!IsActive())
	{
		return;
	}
	ClearHoldTimer();
	if (ActiveWheel)
	{
		ConfirmWheel(ActiveWheel);
	}
	else
	{
		HandleTap();
	}
	EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}

void UWheelInputAbility::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo))
	{
		ClearHoldTimer();
		if (ActiveWheel)
		{
			UCommonUIExtensions::PopContentFromLayer(ActiveWheel);
			ActiveWheel = nullptr;
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UWheelInputAbility::ClearHoldTimer()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(HoldTimer);
	}
}

UCommonActivatableWidget* UWheelInputAbility::PushWheel(TSubclassOf<UCommonActivatableWidget> WidgetClass) const
{
	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	const APlayerController* Controller = ActorInfo ? ActorInfo->PlayerController.Get() : nullptr;
	const ULocalPlayer* Player = Controller ? Controller->GetLocalPlayer() : nullptr;
	return Player && WidgetClass && WheelLayerTag.IsValid()
		? UCommonUIExtensions::PushContentToLayer_ForPlayer(Player, WheelLayerTag, WidgetClass) : nullptr;
}

UItemWheelInputAbility::UItemWheelInputAbility()
	: SetSlotEventTag(FGameplayTag::RequestGameplayTag(TEXT("Event.QuickBar.SetSlot.3")))
{
}

void UItemWheelInputAbility::OpenWheel()
{
	if (UItemSelectionWheelWidget* Wheel = Cast<UItemSelectionWheelWidget>(PushWheel(WheelWidgetClass)))
	{
		if (Wheel->SetupItemWheel() > 0)
		{
			ActiveWheel = Wheel;
		}
		else
		{
			UCommonUIExtensions::PopContentFromLayer(Wheel);
		}
	}
}

void UItemWheelInputAbility::ConfirmWheel(UCommonActivatableWidget* Wheel)
{
	const UItemSelectionWheelWidget* ItemWheel = Cast<UItemSelectionWheelWidget>(Wheel);
	UInventoryItemInstance* Item = ItemWheel ? ItemWheel->GetSelectedItem() : nullptr;
	AActor* Avatar = GetAvatarActorFromActorInfo();
	if (UQuickBarRequestComponent* Request = Avatar && Item ? Avatar->FindComponentByClass<UQuickBarRequestComponent>() : nullptr)
	{
		Request->ServerPlaceItemInQuickBar(Item);
	}
}

void UItemWheelInputAbility::HandleTap()
{
	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo(); ASC && SetSlotEventTag.IsValid())
	{
		FGameplayEventData Payload;
		Payload.EventTag = SetSlotEventTag;
		ASC->HandleGameplayEvent(SetSlotEventTag, &Payload);
	}
}

void UTechniqueWheelInputAbility::OpenWheel()
{
	UYanTechniqueComponent* Techniques = GetTechniqueComponent();
	if (!Techniques || !WheelWidgetClass)
	{
		return;
	}
	TArray<FText> Labels;
	OptionHandles.Reset();
	Techniques->CollectAvailableTechniques(OptionHandles, Labels);
	OptionRestoreTags.Init(FGameplayTag(), OptionHandles.Num());
	if (Techniques->HasRestoreOpportunity())
	{
		TArray<FGameplayTag> RestorableTags;
		TArray<FText> BurntNames;
		Techniques->CollectRestorableTechniques(RestorableTags, BurntNames);
		for (int32 Index = 0; Index < FMath::Min(RestorableTags.Num(), BurntNames.Num()); ++Index)
		{
			OptionHandles.Add(FGameplayAbilitySpecHandle());
			OptionRestoreTags.Add(RestorableTags[Index]);
			Labels.Add(FText::FromString(RestoreOptionPrefix.ToString() + BurntNames[Index].ToString()));
		}
	}
	if (!Labels.IsEmpty())
	{
		if (URadialSelectionWidget* Wheel = Cast<URadialSelectionWidget>(PushWheel(WheelWidgetClass)))
		{
			ActiveWheel = Wheel;
			Wheel->SetupWheel(MoveTemp(Labels));
		}
	}
}

void UTechniqueWheelInputAbility::ConfirmWheel(UCommonActivatableWidget* Wheel)
{
	const URadialSelectionWidget* RadialWheel = Cast<URadialSelectionWidget>(Wheel);
	const int32 Index = RadialWheel ? RadialWheel->GetSelectedSector() : INDEX_NONE;
	if (!OptionRestoreTags.IsValidIndex(Index) || !OptionHandles.IsValidIndex(Index))
	{
		return;
	}
	if (const FGameplayTag Tag = OptionRestoreTags[Index]; Tag.IsValid())
	{
		if (UYanTechniqueComponent* Techniques = GetTechniqueComponent())
		{
			Techniques->ServerCommitRestore(Tag);
		}
		return;
	}
	SelectedTechniqueHandle = OptionHandles[Index];
	ActivateTechnique(SelectedTechniqueHandle);
}

void UTechniqueWheelInputAbility::HandleTap()
{
	ActivateTechnique(SelectedTechniqueHandle);
}

UYanTechniqueComponent* UTechniqueWheelInputAbility::GetTechniqueComponent() const
{
	AActor* Avatar = GetAvatarActorFromActorInfo();
	return Avatar ? Avatar->FindComponentByClass<UYanTechniqueComponent>() : nullptr;
}

void UTechniqueWheelInputAbility::ActivateTechnique(FGameplayAbilitySpecHandle Handle) const
{
	UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo();
	FGameplayAbilitySpec* Spec = ASC && Handle.IsValid() ? ASC->FindAbilitySpecFromHandle(Handle) : nullptr;
	if (!Spec)
	{
		return;
	}
	if (Spec->IsActive())
	{
		FGameplayEventData Payload;
		Payload.EventTag = FGameplayTag::RequestGameplayTag(TEXT("Event.Technique.Toggle"));
		ASC->HandleGameplayEvent(Payload.EventTag, &Payload);
	}
	else
	{
		ASC->TryActivateAbility(Handle);
	}
}
