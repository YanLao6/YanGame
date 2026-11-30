#pragma once

#include "TimerManager.h"
#include "YanUserWidget.h"
#include "LoadoutWidgets.generated.h"


class UButton;
class UPanelWidget;
class UProgressBar;
class UTextBlock;
class UActorComponent;

/** 在 HUD 显示占领进度或可用的特长槽位。 */
UCLASS(Blueprintable)
class YANGAMEUI_API ULoadoutPromptWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	ULoadoutPromptWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> PromptText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UProgressBar> CaptureBar;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout")
	FText PendingPrompt;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout")
	FText CapturingPrompt;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout", meta = (ClampMin = "0.05"))
	float UpdateInterval = 0.1f;

private:
	UFUNCTION()
	void Refresh();

	FTimerHandle UpdateTimer;
};

/** 展示候选特长并向拥有者的组件提交选择。 */
UCLASS(Blueprintable)
class YANGAMEUI_API ULoadoutSelectWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	ULoadoutSelectWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> SpecialtyBox;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> StatusText;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout")
	FLinearColor AvailableColor = FLinearColor::White;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout")
	FLinearColor SelectedColor = FLinearColor(0.20f, 0.70f, 1.00f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Loadout")
	bool bCloseWhenNoSlotLeft = true;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout", meta = (ClampMin = "0.05"))
	float UpdateInterval = 0.2f;

private:
	UFUNCTION()
	void OnSpecialty0Clicked();

	UFUNCTION()
	void OnSpecialty1Clicked();

	UFUNCTION()
	void OnSpecialty2Clicked();

	UFUNCTION()
	void OnSpecialty3Clicked();

	UFUNCTION()
	void Refresh();

	void RequestSelect(int32 Index);
	void BuildSpecialtyButtons(UActorComponent* Loadout);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UButton>> SpecialtyButtons;

	TWeakObjectPtr<UActorComponent> DisplayedLoadout;
	FTimerHandle UpdateTimer;
};

