#pragma once

#include "DataRegistryId.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "TimerManager.h"
#include "YanUserWidget.h"
#include "EquipmentWidgets.generated.h"

class UCanvasPanel;
class UCommonTextBlock;
class UImage;
class UInventoryItemInstance;
class UMaterialInstanceDynamic;
class UPanelWidget;
struct FQuickBarActiveIndexChangedMessage;
struct FQuickBarSlotsChangedMessage;

UCLASS(Blueprintable)
class UInventorySlotWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	/** 更新图标和高亮；图标尚未完成加载时返回 false。 */
	UFUNCTION(BlueprintCallable, Category = "Slot")
	bool SetSlotItem(UInventoryItemInstance* Item, bool IsActive, int32 KeySlotIndex);

protected:
	virtual void RefreshKeyPrompt(int32 KeySlotIndex) {}

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UImage> IconImage;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UImage> HighlightImage;

	UPROPERTY(EditDefaultsOnly, Category = "Slot", meta = (ClampMin = "0", ClampMax = "1"))
	float EmptyOpacity = 0.15f;
};

UCLASS(Blueprintable)
class UQuickBarSlotWidget : public UInventorySlotWidget
{
	GENERATED_BODY()

protected:
	virtual void RefreshKeyPrompt(int32 KeySlotIndex) override;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UImage> KeyIcon;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UCommonTextBlock> NameText;
};

UCLASS(Blueprintable)
class UInventoryPanelWidget : public UYanUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> BackpackContainer;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> QuickBarSlotContainer;

	UPROPERTY(EditDefaultsOnly, Category = "Inventory")
	TSubclassOf<UQuickBarSlotWidget> SlotWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "Inventory", meta = (ClampMin = "0.05"))
	float UpdateInterval = 0.2f;

private:
	void RefreshInventory();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventorySlotWidget>> BackpackSlots;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventorySlotWidget>> QuickBarSlots;

	FTimerHandle UpdateTimer;
};

UCLASS(Blueprintable)
class UQuickBarPanelWidget : public UYanUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> SlotContainer;

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar")
	TSubclassOf<UQuickBarSlotWidget> SlotWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar")
	TArray<int32> SlotIndices;

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (ClampMin = "0.05"))
	float SyncRetryInterval = 0.25f;

private:
	void HandleSlotsChanged(FGameplayTag Channel, const FQuickBarSlotsChangedMessage& Payload);
	void HandleActiveIndexChanged(FGameplayTag Channel, const FQuickBarActiveIndexChangedMessage& Payload);
	void PullFromComponent();
	void RefreshQuickBar();
	void SetRetry(bool bEnable);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventorySlotWidget>> SlotWidgets;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventoryItemInstance>> CachedSlots;

	int32 CachedActiveIndex = INDEX_NONE;
	FTimerHandle RetryTimer;
	FGameplayMessageListenerHandle SlotsListener;
	FGameplayMessageListenerHandle ActiveIndexListener;
};

/** 径向轮盘的输入方式和扇区选择。 */
UCLASS(Blueprintable)
class URadialSelectionWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	URadialSelectionWidget(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Wheel")
	void SetupWheel(TArray<FText> Labels);

	UFUNCTION(BlueprintPure, Category = "Wheel")
	int32 GetSelectedSector() const { return SelectedSector; }

protected:
	UFUNCTION(BlueprintImplementableEvent, Category = "Wheel")
	void OnWheelSetup(const TArray<FText>& Labels);

	UFUNCTION(BlueprintNativeEvent, Category = "Wheel")
	void OnSelectionChanged(int32 SectorIndex);
	virtual void OnSelectionChanged_Implementation(int32 SectorIndex);

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel")
	float DeadZoneRadius = 40.0f;

private:
	void UpdateSelectionFromCursor();
	int32 SectorCount = 0;
	int32 SelectedSector = INDEX_NONE;
	FTimerHandle SelectionTimer;
};

UCLASS(Blueprintable)
class UItemSelectionWheelWidget : public URadialSelectionWidget
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "ItemWheel")
	int32 SetupItemWheel();

	UFUNCTION(BlueprintPure, Category = "ItemWheel")
	UInventoryItemInstance* GetSelectedItem() const;

protected:
	virtual void OnSelectionChanged_Implementation(int32 SectorIndex) override;
	virtual void NativeDestruct() override;

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel")
	FDataRegistryType RegistryType;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UCanvasPanel> OptionContainer;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UImage> RingImage;

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel")
	TSubclassOf<UInventorySlotWidget> OptionWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel|Layout", meta = (ClampMin = "0.0"))
	float IconRadius = 180.0f;

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel|Layout")
	FVector2D IconSize = FVector2D(96.0, 96.0);

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel|Ring", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float RingInnerRadius = 0.25f;

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel|Ring", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float RingOuterRadius = 0.5f;

	UPROPERTY(EditDefaultsOnly, Category = "ItemWheel", meta = (ClampMin = "0.05"))
	float IconRefreshInterval = 0.1f;

private:
	bool RefreshOptionWidgets();
	void PollIconRefresh();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventoryItemInstance>> Options;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInventorySlotWidget>> OptionWidgets;

	FTimerHandle IconTimer;
};
