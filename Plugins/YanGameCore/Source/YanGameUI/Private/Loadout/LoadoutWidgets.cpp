#include "Loadout/LoadoutWidgets.h"

#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameplayWidgetBindings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LoadoutWidgets)

#define LOCTEXT_NAMESPACE "LoadoutWidgets"

namespace
{
	using GameplayWidgetBindings::FCall;

	UActorComponent* FindLoadout(const APlayerController* Controller)
	{
		const APlayerState* PlayerState = Controller ? Controller->GetPlayerState<APlayerState>() : nullptr;
		return GameplayWidgetBindings::FindComponent(PlayerState, TEXT("YanLoadoutComponent"));
	}

	int32 ReadPendingSlots(UActorComponent* Loadout)
	{
		FCall Call(Loadout, TEXT("GetPendingSlotCount"));
		Call.Invoke();
		return Call.IntResult();
	}

	bool IsSpecialtySelected(UActorComponent* Loadout, int32 Index)
	{
		FCall Call(Loadout, TEXT("IsSpecialtySelected"));
		Call.SetIndex(Index);
		Call.Invoke();
		return Call.BoolResult();
	}
}

ULoadoutPromptWidget::ULoadoutPromptWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PendingPrompt = LOCTEXT("PendingPrompt", "按 Tab 选择新特长");
	CapturingPrompt = LOCTEXT("CapturingPrompt", "占领中…");
}

void ULoadoutPromptWidget::NativeConstruct()
{
	Super::NativeConstruct();
	Refresh();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::Refresh, FMath::Max(UpdateInterval, 0.05f), true);
	}
}

void ULoadoutPromptWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void ULoadoutPromptWidget::Refresh()
{
	UActorComponent* Loadout = FindLoadout(GetOwningPlayer());
	const bool bPending = ReadPendingSlots(Loadout) > 0;
	FCall Capture(Loadout, TEXT("GetCaptureProgress"));
	Capture.Invoke();
	const float CaptureProgress = Capture.FloatResult();
	if (!bPending && CaptureProgress <= 0.0f)
	{
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	SetVisibility(ESlateVisibility::HitTestInvisible);
	if (PromptText)
	{
		PromptText->SetText(bPending ? PendingPrompt : CapturingPrompt);
	}
	if (CaptureBar)
	{
		CaptureBar->SetPercent(bPending ? 1.0f : FMath::Clamp(CaptureProgress, 0.0f, 1.0f));
	}
}

ULoadoutSelectWidget::ULoadoutSelectWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InputConfig = EModularInputWidgetInputMode::GameAndMenu;
	bIsBackHandler = true;
}

void ULoadoutSelectWidget::NativeConstruct()
{
	Super::NativeConstruct();
	Refresh();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::Refresh, FMath::Max(UpdateInterval, 0.05f), true);
	}
}

void ULoadoutSelectWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void ULoadoutSelectWidget::BuildSpecialtyButtons(UActorComponent* Loadout)
{
	if (!SpecialtyBox)
	{
		return;
	}
	SpecialtyBox->ClearChildren();
	SpecialtyButtons.Reset();
	if (!Loadout)
	{
		return;
	}

	const FArrayProperty* Specialties = FindFProperty<FArrayProperty>(Loadout->GetClass(), TEXT("AvailableSpecialties"));
	const FStructProperty* Entry = Specialties ? CastField<FStructProperty>(Specialties->Inner) : nullptr;
	const FTextProperty* DisplayName = Entry ? FindFProperty<FTextProperty>(Entry->Struct, TEXT("DisplayName")) : nullptr;
	if (!DisplayName)
	{
		return;
	}
	FScriptArrayHelper SpecialtyArray(Specialties, Specialties->ContainerPtrToValuePtr<void>(Loadout));
	const int32 Count = FMath::Min(SpecialtyArray.Num(), 4);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		UButton* Button = NewObject<UButton>(this);
		UTextBlock* Label = NewObject<UTextBlock>(this);
		Label->SetText(DisplayName->GetPropertyValue_InContainer(SpecialtyArray.GetRawPtr(Index)));
		Button->SetContent(Label);
		SpecialtyBox->AddChild(Button);
		SpecialtyButtons.Add(Button);
	}
	if (Count > 0)
	{
		SpecialtyButtons[0]->OnClicked.AddUniqueDynamic(this, &ThisClass::OnSpecialty0Clicked);
	}
	if (Count > 1)
	{
		SpecialtyButtons[1]->OnClicked.AddUniqueDynamic(this, &ThisClass::OnSpecialty1Clicked);
	}
	if (Count > 2)
	{
		SpecialtyButtons[2]->OnClicked.AddUniqueDynamic(this, &ThisClass::OnSpecialty2Clicked);
	}
	if (Count > 3)
	{
		SpecialtyButtons[3]->OnClicked.AddUniqueDynamic(this, &ThisClass::OnSpecialty3Clicked);
	}
}

void ULoadoutSelectWidget::Refresh()
{
	UActorComponent* Loadout = FindLoadout(GetOwningPlayer());
	if (DisplayedLoadout.Get() != Loadout || (!Loadout && !SpecialtyButtons.IsEmpty()))
	{
		BuildSpecialtyButtons(Loadout);
		DisplayedLoadout = Loadout;
	}
	if (!Loadout)
	{
		if (StatusText)
		{
			StatusText->SetText(LOCTEXT("Waiting", "正在等待对局数据…"));
		}
		return;
	}

	const int32 Pending = ReadPendingSlots(Loadout);
	for (int32 Index = 0; Index < SpecialtyButtons.Num(); ++Index)
	{
		const bool bSelected = IsSpecialtySelected(Loadout, Index);
		SpecialtyButtons[Index]->SetIsEnabled(Pending > 0 && !bSelected);
		SpecialtyButtons[Index]->SetBackgroundColor(bSelected ? SelectedColor : AvailableColor);
	}
	if (StatusText)
	{
		if (Pending > 0)
		{
			StatusText->SetText(FText::Format(LOCTEXT("Pending", "可选 {0} 项特长"), Pending));
		}
		else
		{
			FCall UnlockState(Loadout, TEXT("IsFullyUnlocked"));
			UnlockState.Invoke();
			StatusText->SetText(UnlockState.BoolResult() ? LOCTEXT("AllUnlocked", "特长已全部解锁") : LOCTEXT("NextSlot", "占领资源点解锁下一项特长"));
		}
	}
}

void ULoadoutSelectWidget::RequestSelect(int32 Index)
{
	UActorComponent* Loadout = FindLoadout(GetOwningPlayer());
	const int32 Pending = ReadPendingSlots(Loadout);
	if (!Loadout || Loadout != DisplayedLoadout.Get() || !SpecialtyButtons.IsValidIndex(Index) || Pending <= 0 || IsSpecialtySelected(Loadout, Index))
	{
		return;
	}
	FCall Request(Loadout, TEXT("RequestSelectSpecialty"));
	if (!Request.Find<FIntProperty>(TEXT("Index")))
	{
		return;
	}
	Request.SetIndex(Index);
	Request.Invoke();
	const bool bClose = bCloseWhenNoSlotLeft && Pending == 1;
	if (bClose)
	{
		DeactivateWidget();
	}
}

void ULoadoutSelectWidget::OnSpecialty0Clicked()
{
	RequestSelect(0);
}

void ULoadoutSelectWidget::OnSpecialty1Clicked()
{
	RequestSelect(1);
}

void ULoadoutSelectWidget::OnSpecialty2Clicked()
{
	RequestSelect(2);
}

void ULoadoutSelectWidget::OnSpecialty3Clicked()
{
	RequestSelect(3);
}

#undef LOCTEXT_NAMESPACE
