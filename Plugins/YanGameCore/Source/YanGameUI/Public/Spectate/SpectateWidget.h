#pragma once

#include "TimerManager.h"
#include "YanUserWidget.h"
#include "SpectateWidget.generated.h"


class UTextBlock;

/** 显示观战目标和操作提示。 */
UCLASS(Blueprintable)
class YANGAMEUI_API USpectateWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	USpectateWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> TargetNameText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> HintText;

	UPROPERTY(EditDefaultsOnly, Category = "Spectate")
	FText FreeCameraLabel;

	UPROPERTY(EditDefaultsOnly, Category = "Spectate")
	FText HintLabel;

	UPROPERTY(EditDefaultsOnly, Category = "Spectate", meta = (ClampMin = "0.05"))
	float UpdateInterval = 0.2f;

private:
	UFUNCTION()
	void RefreshTargetName();

	FTimerHandle UpdateTimer;
};

