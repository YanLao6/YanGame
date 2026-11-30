#include "EquipmentWidgets.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "CommonTextBlock.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Equipment/QuickBarComponent.h"
#include "GameFramework/PlayerController.h"
#include "Inventory/InventoryItemInstance.h"
#include "Inventory/InventoryManagerComponent.h"
#include "ItemDisplay/EquipmentDisplaySubsystem.h"
#include "ItemDisplay/ItemDisplayTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ModularExperienceUtils.h"
#include "UI/ModularGameplayUIUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EquipmentWidgets)

namespace
{
	UEquipmentDisplaySubsystem* GetDisplaySubsystem(const UUserWidget& Widget)
	{
		const UWorld* World = Widget.GetWorld();
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		return GameInstance ? GameInstance->GetSubsystem<UEquipmentDisplaySubsystem>() : nullptr;
	}

	/** 子控件数量不变时重用现有实例，避免异步图标重试反复创建控件。 */
	bool SyncSlots(UUserWidget& Owner, UPanelWidget* Container, TSubclassOf<UInventorySlotWidget> SlotClass,
		TArray<TObjectPtr<UInventorySlotWidget>>& Pool, TConstArrayView<UInventoryItemInstance*> Items,
		int32 ActiveIndex = INDEX_NONE, TConstArrayView<int32> KeySlotIndices = {})
	{
		if (!Container || !SlotClass)
		{
			return false;
		}
		if (Pool.Num() != Items.Num())
		{
			Container->ClearChildren();
			Pool.Reset();
			APlayerController* Controller = Owner.GetOwningPlayer();
			if (!Controller)
			{
				return Items.IsEmpty();
			}
			for (int32 Index = 0; Index < Items.Num(); ++Index)
			{
				UInventorySlotWidget* Slot = CreateWidget<UInventorySlotWidget>(Controller, SlotClass);
				if (!Slot)
				{
					Container->ClearChildren();
					Pool.Reset();
					return false;
				}
				Container->AddChild(Slot);
				Pool.Add(Slot);
			}
		}
		bool bReady = true;
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			const int32 KeySlotIndex = KeySlotIndices.IsValidIndex(Index) ? KeySlotIndices[Index] : INDEX_NONE;
			bReady = Pool[Index]->SetSlotItem(Items[Index], Index == ActiveIndex, KeySlotIndex) && bReady;
		}
		return bReady;
	}
}

bool UInventorySlotWidget::SetSlotItem(UInventoryItemInstance* Item, bool IsActive, int32 KeySlotIndex)
{
	if (HighlightImage)
	{
		HighlightImage->SetVisibility(IsActive ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	RefreshKeyPrompt(KeySlotIndex);

	FItemDisplayView View;
	if (UEquipmentDisplaySubsystem* Display = GetDisplaySubsystem(*this); Item && Display && Display->GetDisplayForItem(Item, View) && View.Icon)
	{
		if (IconImage)
		{
			IconImage->SetBrushFromTexture(View.Icon);
			IconImage->SetColorAndOpacity(View.TintColor);
		}
		return true;
	}
	if (IconImage)
	{
		IconImage->SetColorAndOpacity(FLinearColor(1.0f, 1.0f, 1.0f, EmptyOpacity));
	}
	return Item == nullptr;
}

void UQuickBarSlotWidget::RefreshKeyPrompt(int32 KeySlotIndex)
{
	const APlayerController* Controller = GetOwningPlayer();
	const FGameplayTag InputTag = UQuickBarComponent::GetSlotInputTag(KeySlotIndex);
	const FKey Key = Controller && InputTag.IsValid() ? UModularExperienceUtils::GetKeyValueByTag(Controller, InputTag) : FKey();
	FSlateBrush Brush;
	const bool bShowIcon = Key.IsValid() && KeyIcon && UModularGameplayUIUtils::GetKeyBrush(Controller, Key, Brush);
	if (KeyIcon)
	{
		if (bShowIcon)
		{
			KeyIcon->SetBrush(Brush);
		}
		KeyIcon->SetVisibility(bShowIcon ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (NameText)
	{
		const bool bShowText = Key.IsValid() && !bShowIcon;
		NameText->SetText(bShowText ? Key.GetDisplayName(false) : FText());
		NameText->SetVisibility(bShowText ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UInventoryPanelWidget::NativeConstruct()
{
	Super::NativeConstruct();
	RefreshInventory();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::RefreshInventory, FMath::Max(UpdateInterval, 0.05f), true);
	}
}

void UInventoryPanelWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void UInventoryPanelWidget::RefreshInventory()
{
	APlayerController* Controller = GetOwningPlayer();
	if (!Controller || !SlotWidgetClass)
	{
		return;
	}
	const UQuickBarComponent* QuickBar = Controller->FindComponentByClass<UQuickBarComponent>();
	const TArray<UInventoryItemInstance*> QuickBarItems = QuickBar ? QuickBar->GetSlots() : TArray<UInventoryItemInstance*>();
	TArray<int32> KeySlots;
	for (int32 Index = 0; Index < QuickBarItems.Num(); ++Index)
	{
		KeySlots.Add(Index);
	}
	SyncSlots(*this, QuickBarSlotContainer, SlotWidgetClass, QuickBarSlots, QuickBarItems,
		QuickBar ? QuickBar->GetActiveSlotIndex() : INDEX_NONE, KeySlots);

	if (const UInventoryManagerComponent* Inventory = Controller->FindComponentByClass<UInventoryManagerComponent>())
	{
		TArray<UInventoryItemInstance*> Backpack = Inventory->GetAllItems();
		Backpack.RemoveAll([&QuickBarItems](const UInventoryItemInstance* Item) { return !Item || QuickBarItems.Contains(Item); });
		SyncSlots(*this, BackpackContainer, SlotWidgetClass, BackpackSlots, Backpack);
	}
}

void UQuickBarPanelWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SlotsListener.Unregister();
	ActiveIndexListener.Unregister();
	if (UGameplayMessageSubsystem::HasInstance(this))
	{
		UGameplayMessageSubsystem& Router = UGameplayMessageSubsystem::Get(this);
		SlotsListener = Router.RegisterListener(FGameplayTag::RequestGameplayTag(TEXT("EM.QuickBar.Message.SlotsChanged")), this, &ThisClass::HandleSlotsChanged);
		ActiveIndexListener = Router.RegisterListener(FGameplayTag::RequestGameplayTag(TEXT("EM.QuickBar.Message.ActiveIndexChanged")), this, &ThisClass::HandleActiveIndexChanged);
	}
	PullFromComponent();
}

void UQuickBarPanelWidget::NativeDestruct()
{
	SlotsListener.Unregister();
	ActiveIndexListener.Unregister();
	SetRetry(false);
	Super::NativeDestruct();
}

void UQuickBarPanelWidget::HandleSlotsChanged(FGameplayTag, const FQuickBarSlotsChangedMessage& Payload)
{
	if (Payload.Owner && Payload.Owner == GetOwningPlayer())
	{
		CachedSlots = Payload.Slots;
		RefreshQuickBar();
	}
}

void UQuickBarPanelWidget::HandleActiveIndexChanged(FGameplayTag, const FQuickBarActiveIndexChangedMessage& Payload)
{
	if (Payload.Owner && Payload.Owner == GetOwningPlayer())
	{
		CachedActiveIndex = Payload.ActiveIndex;
		RefreshQuickBar();
	}
}

void UQuickBarPanelWidget::PullFromComponent()
{
	const APlayerController* Controller = GetOwningPlayer();
	if (const UQuickBarComponent* QuickBar = Controller ? Controller->FindComponentByClass<UQuickBarComponent>() : nullptr)
	{
		const TArray<UInventoryItemInstance*> Items = QuickBar->GetSlots();
		CachedSlots.Reset(Items.Num());
		for (UInventoryItemInstance* Item : Items)
		{
			CachedSlots.Add(Item);
		}
		CachedActiveIndex = QuickBar->GetActiveSlotIndex();
		RefreshQuickBar();
	}
	else
	{
		SetRetry(true);
	}
}

void UQuickBarPanelWidget::RefreshQuickBar()
{
	if (!SlotContainer || !SlotWidgetClass)
	{
		SetRetry(false);
		return;
	}
	TArray<UInventoryItemInstance*> VisibleItems;
	TArray<int32> VisibleSlots;
	int32 VisibleActive = INDEX_NONE;
	const int32 Count = SlotIndices.IsEmpty() ? CachedSlots.Num() : SlotIndices.Num();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 SlotIndex = SlotIndices.IsEmpty() ? Index : SlotIndices[Index];
		if (CachedSlots.IsValidIndex(SlotIndex))
		{
			if (SlotIndex == CachedActiveIndex)
			{
				VisibleActive = VisibleItems.Num();
			}
			VisibleItems.Add(CachedSlots[SlotIndex]);
			VisibleSlots.Add(SlotIndex);
		}
	}
	const bool bReady = SyncSlots(*this, SlotContainer, SlotWidgetClass, SlotWidgets, VisibleItems, VisibleActive, VisibleSlots);
	SetRetry(!bReady || CachedSlots.IsEmpty());
}

void UQuickBarPanelWidget::SetRetry(bool bEnable)
{
	if (UWorld* World = GetWorld())
	{
		FTimerManager& Timers = World->GetTimerManager();
		if (!bEnable)
		{
			Timers.ClearTimer(RetryTimer);
		}
		else if (!Timers.IsTimerActive(RetryTimer))
		{
			Timers.SetTimer(RetryTimer, this, &ThisClass::PullFromComponent, FMath::Max(SyncRetryInterval, 0.05f), true);
		}
	}
}

URadialSelectionWidget::URadialSelectionWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InputConfig = EModularInputWidgetInputMode::GameAndMenu;
	GameMouseCaptureMode = EMouseCaptureMode::NoCapture;
}

void URadialSelectionWidget::SetupWheel(TArray<FText> Labels)
{
	SectorCount = Labels.Num();
	SelectedSector = SectorCount > 0 ? 0 : INDEX_NONE;
	if (APlayerController* Controller = GetOwningPlayer())
	{
		const FVector2D Center = UWidgetLayoutLibrary::GetViewportSize(this) * 0.5;
		Controller->SetMouseLocation(FMath::RoundToInt(Center.X), FMath::RoundToInt(Center.Y));
	}
	OnWheelSetup(Labels);
	OnSelectionChanged(SelectedSector);
}

void URadialSelectionWidget::OnSelectionChanged_Implementation(int32)
{
}

void URadialSelectionWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(SelectionTimer, this, &ThisClass::UpdateSelectionFromCursor, 0.016f, true);
	}
}

void URadialSelectionWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(SelectionTimer);
	}
	Super::NativeDestruct();
}

void URadialSelectionWidget::UpdateSelectionFromCursor()
{
	if (SectorCount <= 1 || !GetOwningPlayer())
	{
		return;
	}
	const FVector2D Offset = UWidgetLayoutLibrary::GetMousePositionOnViewport(this) - UWidgetLayoutLibrary::GetViewportSize(this) * 0.5;
	if (Offset.SizeSquared() < FMath::Square(DeadZoneRadius))
	{
		return;
	}
	const double Angle = FMath::UnwindRadians(FMath::Atan2(Offset.X, -Offset.Y));
	const int32 Sector = (FMath::RoundToInt(Angle * SectorCount / (2.0 * UE_DOUBLE_PI)) + SectorCount) % SectorCount;
	if (Sector != SelectedSector)
	{
		SelectedSector = Sector;
		OnSelectionChanged(Sector);
	}
}

int32 UItemSelectionWheelWidget::SetupItemWheel()
{
	Options.Reset();
	TArray<UInventoryItemInstance*> Items;
	if (APlayerController* Controller = GetOwningPlayer(); Controller && !RegistryType.GetName().IsNone())
	{
		if (const UInventoryManagerComponent* Inventory = Controller->FindComponentByClass<UInventoryManagerComponent>())
		{
			for (UInventoryItemInstance* Item : Inventory->GetAllItems())
			{
				const UInventoryFragment_ItemDisplay* Fragment = Item ? Item->FindFragmentByClass<UInventoryFragment_ItemDisplay>() : nullptr;
				if (Fragment && Fragment->DisplayId.RegistryType == RegistryType)
				{
					Items.Add(Item);
				}
			}
		}
	}
	UEquipmentDisplaySubsystem* Display = GetDisplaySubsystem(*this);
	if (Display)
	{
		Display->SortItemsByDisplayOrder(RegistryType, Items);
	}
	TArray<FText> Labels;
	for (UInventoryItemInstance* Item : Items)
	{
		Options.Add(Item);
		FItemDisplayView View;
		if (Display)
		{
			Display->GetDisplayForItem(Item, View);
		}
		Labels.Add(View.DisplayName);
	}
	SetupWheel(MoveTemp(Labels));
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(IconTimer);
		if (!Options.IsEmpty() && !RefreshOptionWidgets())
		{
			World->GetTimerManager().SetTimer(IconTimer, this, &ThisClass::PollIconRefresh, FMath::Max(IconRefreshInterval, 0.05f), true);
		}
	}
	return Options.Num();
}

UInventoryItemInstance* UItemSelectionWheelWidget::GetSelectedItem() const
{
	const int32 Sector = GetSelectedSector();
	return Options.IsValidIndex(Sector) ? Options[Sector].Get() : nullptr;
}

void UItemSelectionWheelWidget::OnSelectionChanged_Implementation(int32 SectorIndex)
{
	Super::OnSelectionChanged_Implementation(SectorIndex);
	RefreshOptionWidgets();
	if (UMaterialInstanceDynamic* Material = RingImage ? RingImage->GetDynamicMaterial() : nullptr)
	{
		Material->SetScalarParameterValue(TEXT("InnerRadius"), RingInnerRadius);
		Material->SetScalarParameterValue(TEXT("OuterRadius"), RingOuterRadius);
		Material->SetScalarParameterValue(TEXT("SectorCount"), static_cast<float>(Options.Num()));
		Material->SetScalarParameterValue(TEXT("SelectedSector"), static_cast<float>(SectorIndex));
	}
}

void UItemSelectionWheelWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(IconTimer);
	}
	Super::NativeDestruct();
}

void UItemSelectionWheelWidget::PollIconRefresh()
{
	if (RefreshOptionWidgets())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(IconTimer);
		}
	}
}

bool UItemSelectionWheelWidget::RefreshOptionWidgets()
{
	if (!OptionContainer || !OptionWidgetClass)
	{
		return true;
	}
	TArray<UInventoryItemInstance*> Items;
	for (UInventoryItemInstance* Item : Options)
	{
		Items.Add(Item);
	}
	const int32 OldCount = OptionWidgets.Num();
	const bool bReady = SyncSlots(*this, OptionContainer, OptionWidgetClass, OptionWidgets, Items, GetSelectedSector());
	const int32 Count = OptionWidgets.Num();
	if (Count != OldCount)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (UCanvasPanelSlot* CanvasSlot = UWidgetLayoutLibrary::SlotAsCanvasSlot(OptionWidgets[Index]))
			{
				const double Angle = 2.0 * UE_DOUBLE_PI * Index / Count;
				CanvasSlot->SetAnchors(FAnchors(0.5f));
				CanvasSlot->SetAlignment(FVector2D(0.5, 0.5));
				CanvasSlot->SetSize(IconSize);
				CanvasSlot->SetPosition(FVector2D(FMath::Sin(Angle), -FMath::Cos(Angle)) * IconRadius);
			}
		}
	}
	return bReady;
}
