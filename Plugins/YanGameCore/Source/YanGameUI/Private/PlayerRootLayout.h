#pragma once

#include "PrimaryGameLayout.h"
#include "PlayerRootLayout.generated.h"

class UCommonActivatableWidgetStack;

/** 将本地玩家根布局中的控件栈注册到对应的 UI 层。 */
UCLASS(Abstract, Blueprintable)
class UPlayerRootLayout : public UPrimaryGameLayout
{
	GENERATED_BODY()

protected:
	//~Begin UUserWidget Interface
	virtual void NativePreConstruct() override;
	//~End UUserWidget Interface

private:
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UCommonActivatableWidgetStack> GameLayer_Stack;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UCommonActivatableWidgetStack> GameMenu_Stack;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UCommonActivatableWidgetStack> Menu_Stack;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UCommonActivatableWidgetStack> Modal_Stack;
};
