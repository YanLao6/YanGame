#include "Mover/MoverCooldownWidget.h"

#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverDataLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverCooldownWidget)

UMoverCooldownWidget::UMoverCooldownWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	LandingHint = NSLOCTEXT("MoverCooldownWidget", "Landing", "落地");
}

void UMoverCooldownWidget::NativeConstruct()
{
	Super::NativeConstruct();
	BuildEntries();
	RefreshCooldowns();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::RefreshCooldowns, FMath::Max(UpdateInterval, 0.01f), true);
	}
}

void UMoverCooldownWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void UMoverCooldownWidget::BuildEntries()
{
	if (!EntryBox)
	{
		return;
	}
	EntryBox->ClearChildren();
	EntryRoots.Reset(Entries.Num());
	EntryBars.Reset(Entries.Num());
	EntryTexts.Reset(Entries.Num());
	ReadyTimes.Init(-1.0, Entries.Num());
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		USizeBox* SizeBox = NewObject<USizeBox>(this);
		UOverlay* Overlay = NewObject<UOverlay>(this);
		UProgressBar* Bar = NewObject<UProgressBar>(this);
		UTextBlock* Text = NewObject<UTextBlock>(this);

		SizeBox->SetWidthOverride(EntrySize.X);
		SizeBox->SetHeightOverride(EntrySize.Y);
		SizeBox->SetContent(Overlay);
		if (UOverlaySlot* BarSlot = Overlay->AddChildToOverlay(Bar))
		{
			BarSlot->SetHorizontalAlignment(HAlign_Fill);
			BarSlot->SetVerticalAlignment(VAlign_Fill);
		}
		Text->SetJustification(ETextJustify::Center);
		if (UOverlaySlot* TextSlot = Overlay->AddChildToOverlay(Text))
		{
			TextSlot->SetHorizontalAlignment(HAlign_Center);
			TextSlot->SetVerticalAlignment(VAlign_Center);
		}
		SizeBox->SetVisibility(ESlateVisibility::Collapsed);
		EntryBox->AddChildToHorizontalBox(SizeBox);
		EntryRoots.Add(SizeBox);
		EntryBars.Add(Bar);
		EntryTexts.Add(Text);
	}
}

void UMoverCooldownWidget::RefreshCooldowns()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const APawn* Pawn = GetOwningPlayerPawn();
	const UMoverComponent* Mover = Pawn ? Pawn->FindComponentByClass<UMoverComponent>() : nullptr;
	const double Now = World->GetTimeSeconds();
	bool bVisibilityChanged = false;
	for (int32 Index = 0; Index < EntryRoots.Num(); ++Index)
	{
		const bool bWasShown = EntryRoots[Index]->GetVisibility() != ESlateVisibility::Collapsed;
		bool bShow = bWasShown;
		const FMoverCooldownEntry& Entry = Entries[Index];
		FYanFatigueEntry Fatigue;
		if (Mover && UMoverDataLibrary::GetFatigueEntry(Mover, Entry.FatigueTag, Fatigue))
		{
			bShow = true;
			ReadyTimes[Index] = -1.0;
			if (Fatigue.bRecoverAfterLanding)
			{
				ShowEntry(Index, 0.0f, RecoveringColor, LandingHint, 1.0f);
			}
			else
			{
				const float Remaining = Fatigue.RecoveryPerSecond > 0.0f ? Fatigue.Fatigue / Fatigue.RecoveryPerSecond : 0.0f;
				const int32 Tenths = FMath::Max(0, FMath::CeilToInt(Remaining * 10.0f));
				const FText Time = FText::FromString(FString::Printf(TEXT("%d.%d"), Tenths / 10, Tenths % 10));
				ShowEntry(Index, 1.0f - Fatigue.Fatigue, RecoveringColor, Time, 1.0f);
			}
		}
		else if (bWasShown)
		{
			if (ReadyTimes[Index] < 0.0)
			{
				ReadyTimes[Index] = Now;
			}
			const double Elapsed = Now - ReadyTimes[Index];
			bShow = Elapsed < FadeOutDuration;
			if (bShow)
			{
				ShowEntry(Index, 1.0f, ReadyColor, Entry.Label, static_cast<float>(1.0 - Elapsed / FadeOutDuration));
			}
		}
		if (bWasShown != bShow)
		{
			EntryRoots[Index]->SetVisibility(bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
			bVisibilityChanged = true;
		}
	}
	if (bVisibilityChanged)
	{
		RefreshSpacing();
	}
}

void UMoverCooldownWidget::ShowEntry(int32 Index, float Percent, const FLinearColor& FillColor, const FText& Text, float Opacity)
{
	EntryBars[Index]->SetPercent(FMath::Clamp(Percent, 0.0f, 1.0f));
	EntryBars[Index]->SetFillColorAndOpacity(FillColor);
	EntryTexts[Index]->SetText(Text);
	EntryRoots[Index]->SetRenderOpacity(FMath::Clamp(Opacity, 0.0f, 1.0f));
}

void UMoverCooldownWidget::RefreshSpacing()
{
	bool bHasVisibleBefore = false;
	for (USizeBox* SizeBox : EntryRoots)
	{
		if (SizeBox->GetVisibility() == ESlateVisibility::Collapsed)
		{
			continue;
		}
		if (UHorizontalBoxSlot* BoxSlot = Cast<UHorizontalBoxSlot>(SizeBox->Slot))
		{
			BoxSlot->SetPadding(FMargin(bHasVisibleBefore ? EntrySpacing : 0.0f, 0.0f, 0.0f, 0.0f));
		}
		bHasVisibleBefore = true;
	}
}
