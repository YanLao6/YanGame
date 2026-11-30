#include "Combat/CombatStatusWidgets.h"

#include "AbilitySystemComponent.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Messages/VerbMessageHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CombatStatusWidgets)

namespace
{
	FText FormatAttributePair(float Current, float Maximum)
	{
		return FText::FromString(FString::Printf(TEXT("%d/%d"), FMath::RoundToInt(Current), FMath::RoundToInt(Maximum)));
	}
}

void UHealthBarWidget::NativePreConstruct()
{
	if (HealthBar)
	{
		HealthBar->SetFillColorAndOpacity(HealthColor);
	}
	if (DamageLagBar)
	{
		DamageLagBar->SetFillColorAndOpacity(DamageLagColor);
	}
	Super::NativePreConstruct();
}

void UHealthBarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	bHasHealthSample = false;
	CurrentFraction = 1.0f;
	LaggedFraction = 1.0f;
	HoldRemaining = 0.0f;
	RefreshBars();
	UpdateHealthBar();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::UpdateHealthBar, FMath::Max(UpdateInterval, 0.01f), true);
	}
}

void UHealthBarWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void UHealthBarWidget::UpdateHealthBar()
{
	const UAbilitySystemComponent* AbilitySystem = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(GetOwningPlayer());
	if (!AbilitySystem)
	{
		bHasHealthSample = false;
		return;
	}
	bool bHealthFound = false;
	bool bMaxFound = false;
	const float Health = AbilitySystem->GetGameplayAttributeValue(HealthAttribute, bHealthFound);
	const float MaxHealth = AbilitySystem->GetGameplayAttributeValue(MaxHealthAttribute, bMaxFound);
	if (!bHealthFound || !bMaxFound || MaxHealth <= 0.0f)
	{
		bHasHealthSample = false;
		return;
	}

	const float NewFraction = FMath::Clamp(Health / MaxHealth, 0.0f, 1.0f);
	if (!bHasHealthSample || NewFraction >= LaggedFraction)
	{
		LaggedFraction = NewFraction;
		HoldRemaining = 0.0f;
	}
	else
	{
		if (NewFraction < CurrentFraction)
		{
			HoldRemaining = DamageLagHold;
		}
		const float Interval = FMath::Max(UpdateInterval, 0.01f);
		if (HoldRemaining > 0.0f)
		{
			HoldRemaining -= Interval;
		}
		else
		{
			LaggedFraction = FMath::Max(NewFraction, LaggedFraction - DamageLagDrainSpeed * Interval);
		}
	}
	CurrentFraction = NewFraction;
	bHasHealthSample = true;
	RefreshBars();
	if (HealthText)
	{
		HealthText->SetText(FormatAttributePair(Health, MaxHealth));
	}
}

void UHealthBarWidget::RefreshBars() const
{
	if (HealthBar)
	{
		HealthBar->SetPercent(CurrentFraction);
	}
	if (DamageLagBar)
	{
		DamageLagBar->SetPercent(LaggedFraction);
	}
}

void UImpulseBarWidget::NativePreConstruct()
{
	if (LoadBar)
	{
		LoadBar->SetFillColorAndOpacity(LoadLowColor);
	}
	Super::NativePreConstruct();
}

void UImpulseBarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	RefreshImpulse();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::RefreshImpulse, FMath::Max(UpdateInterval, 0.01f), true);
	}
}

void UImpulseBarWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void UImpulseBarWidget::RefreshImpulse()
{
	if (const UAbilitySystemComponent* AbilitySystem = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(GetOwningPlayer()))
	{
		RefreshLoad(*AbilitySystem);
		RefreshCharge(*AbilitySystem);
	}
}

void UImpulseBarWidget::RefreshLoad(const UAbilitySystemComponent& AbilitySystem)
{
	bool bLoadFound = false;
	bool bMaxFound = false;
	const float Load = AbilitySystem.GetGameplayAttributeValue(LoadAttribute, bLoadFound);
	const float MaxLoad = AbilitySystem.GetGameplayAttributeValue(MaxLoadAttribute, bMaxFound);
	if (!bLoadFound || !bMaxFound || MaxLoad <= 0.0f)
	{
		return;
	}

	const float Fraction = FMath::Clamp(Load / MaxLoad, 0.0f, 1.0f);
	if (LoadBar)
	{
		const FLinearColor FillColor = Fraction <= 0.5f
			? FMath::Lerp(LoadLowColor, LoadMidColor, Fraction * 2.0f)
			: FMath::Lerp(LoadMidColor, LoadHighColor, (Fraction - 0.5f) * 2.0f);
		LoadBar->SetPercent(Fraction);
		LoadBar->SetFillColorAndOpacity(FillColor);
	}
	if (LoadText)
	{
		LoadText->SetText(FormatAttributePair(Load, MaxLoad));
	}
}

void UImpulseBarWidget::RefreshCharge(const UAbilitySystemComponent& AbilitySystem)
{
	if (!ChargeBox)
	{
		return;
	}
	bool bChargeFound = false;
	const float Charge = AbilitySystem.GetGameplayAttributeValue(ChargeAttribute, bChargeFound);
	if (!bChargeFound)
	{
		return;
	}

	const int32 DesiredCount = FMath::Max(0, FMath::CeilToInt(Charge - 0.001f));
	if (ChargeBars.Num() != DesiredCount)
	{
		RebuildChargeBars(DesiredCount);
	}
	for (int32 Index = 0; Index < ChargeBars.Num(); ++Index)
	{
		ChargeBars[Index]->SetPercent(FMath::Clamp(Charge - Index, 0.0f, 1.0f));
	}
}

void UImpulseBarWidget::RebuildChargeBars(int32 Count)
{
	ChargeBox->ClearChildren();
	ChargeBars.Reset(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		UProgressBar* Bar = NewObject<UProgressBar>(this);
		USizeBox* SizeBox = NewObject<USizeBox>(this);
		Bar->SetFillColorAndOpacity(ChargeColor);
		SizeBox->SetWidthOverride(ChargeSlotSize.X);
		SizeBox->SetHeightOverride(ChargeSlotSize.Y);
		SizeBox->SetContent(Bar);
		if (UHorizontalBoxSlot* BoxSlot = ChargeBox->AddChildToHorizontalBox(SizeBox))
		{
			BoxSlot->SetPadding(FMargin(Index > 0 ? ChargeSlotSpacing : 0.0f, 0.0f, 0.0f, 0.0f));
		}
		ChargeBars.Add(Bar);
	}
}
