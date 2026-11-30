#pragma once

#include "TimerManager.h"
#include "YanUserWidget.h"
#include "HeroSelectWidget.generated.h"


class UButton;
class UHeroSelectionBoardComponent;
class UHeroSelectionComponent;
class UTextBlock;

/** 向选人组件提交选择和确认，并显示服务器看板状态。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UHeroSelectWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	UHeroSelectWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> Hero0Button;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> Hero1Button;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> ConfirmButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Hero0NameText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Hero1NameText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> ConfirmButtonText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> StatusText;

	UPROPERTY(EditDefaultsOnly, Category = "HeroSelect")
	FText ConfirmLabel;

	UPROPERTY(EditDefaultsOnly, Category = "HeroSelect")
	FText CancelReadyLabel;

	UPROPERTY(EditDefaultsOnly, Category = "HeroSelect", meta = (ClampMin = "0.05"))
	float BoardRetryInterval = 0.25f;

private:
	UFUNCTION()
	void OnHero0Clicked();

	UFUNCTION()
	void OnHero1Clicked();

	UFUNCTION()
	void OnConfirmClicked();

	UFUNCTION()
	void OnBoardChanged();

	UFUNCTION()
	void PollBoard();

	UHeroSelectionComponent* GetSelectionComponent() const;
	void Refresh();
	void RefreshHeroNames(const UHeroSelectionComponent* Selection);
	void SetSelectionBoard(UHeroSelectionBoardComponent* Board);

	TWeakObjectPtr<UHeroSelectionBoardComponent> SelectionBoard;
	FTimerHandle RetryTimer;
};

