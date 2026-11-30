#pragma once

#include "CommonUserSubsystem.h"
#include "InputCoreTypes.h"
#include "Input/UIActionBindingHandle.h"
#include "YanUserWidget.h"
#include "StartupLayouts.generated.h"


class UButton;
class UCommonButtonBase;

/** 接收开始按键或按钮输入，成功初始化本地玩家后恢复前端流程。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UStartScreenWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	UStartScreenWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeOnActivated() override;
	virtual void NativeOnDeactivated() override;
	virtual void NativeDestruct() override;

	UPROPERTY()
	TArray<FKey> PrimaryLoggingKeys;

	UPROPERTY()
	TArray<FKey> EmptyLoggingKeys;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> PressStartButton;

	UPROPERTY(Transient)
	TObjectPtr<UCommonUserSubsystem> CUS;

private:
	UFUNCTION()
	void OnPressStartButtonClicked();

	UFUNCTION()
	void OnUserInitializeComplete(const UCommonUserInfo* UserInfo, bool bSuccess, FText Error, ECommonUserPrivilege RequestedPrivilege, ECommonUserOnlineContext OnlineContext);

	void SetListenForLogginInput(bool bShouldListen);
	void StopListening();
};

/** 响应 HUD 上的 Escape 动作，在菜单层异步打开对局菜单。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UGameplayHUDLayout : public UYanUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(EditDefaultsOnly, Category = "Gameplay")
	TSoftClassPtr<UCommonActivatableWidget> EscapeMenuClass;

private:
	void HandleEscapeAction();

	FUIActionBindingHandle EscapeActionBinding;
};

/** 暂停游戏输入，提供继续、设置和返回前端的入口。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UInGameMenuWidget : public UModularInputActivatableWidget
{
	GENERATED_BODY()

public:
	UInGameMenuWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;
	virtual UWidget* NativeGetDesiredFocusTarget() const override;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UCommonButtonBase> ResumeButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UCommonButtonBase> SettingsButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UCommonButtonBase> ReturnToMainMenuButton;

	UPROPERTY(EditDefaultsOnly, Category = "UI|SubPages")
	TSubclassOf<UCommonActivatableWidget> SettingsScreenClass;

private:
	UFUNCTION()
	void OnResumeClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void OnSettingsClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void OnReturnToMainMenuClicked(UCommonButtonBase* Button);
};

