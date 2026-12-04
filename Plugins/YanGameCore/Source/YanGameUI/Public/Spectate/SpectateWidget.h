#pragma once

#include "Spectate/SpectateStatusSource.h"
#include "YanUserWidget.h"
#include "SpectateWidget.generated.h"

#define UE_API YANGAMEUI_API

class UTextBlock;

/**
 * 观战状态条控件。
 *
 * 通过 ISpectateStatusSource 订阅控制器与相机管理器的状态变化事件，
 * 实时呈现被观战玩家名、观战模式（镜像 1P / 镜像 3P / 自由环绕 / 自由飞行）、视角与当前运镜。
 */
UCLASS(MinimalAPI, Blueprintable)
class USpectateWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	UE_API USpectateWidget(const FObjectInitializer& ObjectInitializer);

	/** 手动应用一份观战状态快照，并刷新可见文本。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Spectate")
	UE_API void ApplySpectateStatus(const FSpectateDisplayStatus& Status);

protected:
	//~Begin UUserWidget Interface
	UE_API virtual void NativeConstruct() override;
	UE_API virtual void NativeDestruct() override;
	//~End UUserWidget Interface

	/** 状态变更后的蓝图表现扩展点（如切换图标或显隐徽标）。 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Yan|Spectate", meta = (DisplayName = "On Spectate Status Updated"))
	UE_API void K2_OnSpectateStatusUpdated(const FSpectateDisplayStatus& Status);

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> TargetNameText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> HintText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> SpectateModeText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> PerspectiveModeText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> ActiveShotText;

	UPROPERTY(EditDefaultsOnly, Category = "Spectate")
	FText FreeCameraLabel;

	UPROPERTY(EditDefaultsOnly, Category = "Spectate")
	FText HintLabel;

private:
	void HandleSpectateStatusChanged(const FSpectateDisplayStatus& NewStatus);

	TWeakObjectPtr<UObject> BoundStatusSourceObject;
	FDelegateHandle StatusChangedHandle;
};

#undef UE_API

