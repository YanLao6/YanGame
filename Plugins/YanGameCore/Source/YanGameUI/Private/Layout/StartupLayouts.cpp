#include "Layout/StartupLayouts.h"

#include "CommonButtonBase.h"
#include "CommonUIExtensions.h"
#include "Components/Button.h"
#include "Engine/GameInstance.h"
#include "Input/CommonUIInputTypes.h"
#include "Kismet/GameplayStatics.h"
#include "YanSessionManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StartupLayouts)

UStartScreenWidget::UStartScreenWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryLoggingKeys = { EKeys::SpaceBar, EKeys::Enter, EKeys::Gamepad_Special_Right, EKeys::Gamepad_FaceButton_Bottom };
}

void UStartScreenWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (PressStartButton)
	{
		PressStartButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnPressStartButtonClicked);
	}
}

void UStartScreenWidget::NativeOnActivated()
{
	Super::NativeOnActivated();
	if (PressStartButton)
	{
		PressStartButton->SetIsEnabled(true);
	}
	UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(this);
	CUS = GameInstance ? GameInstance->GetSubsystem<UCommonUserSubsystem>() : nullptr;
	if (CUS)
	{
		CUS->OnUserInitializeComplete.AddUniqueDynamic(this, &ThisClass::OnUserInitializeComplete);
		SetListenForLogginInput(true);
	}
}

void UStartScreenWidget::NativeOnDeactivated()
{
	StopListening();
	Super::NativeOnDeactivated();
}

void UStartScreenWidget::NativeDestruct()
{
	StopListening();
	Super::NativeDestruct();
}

void UStartScreenWidget::OnPressStartButtonClicked()
{
	if (CUS && PressStartButton)
	{
		PressStartButton->SetIsEnabled(false);
		if (!CUS->TryToInitializeForLocalPlay(0, FInputDeviceId(), false))
		{
			PressStartButton->SetIsEnabled(true);
		}
	}
}

void UStartScreenWidget::OnUserInitializeComplete(const UCommonUserInfo* UserInfo, bool bSuccess, FText Error, ECommonUserPrivilege RequestedPrivilege, ECommonUserOnlineContext OnlineContext)
{
	if (!UserInfo || UserInfo->LocalPlayerIndex != 0 || !IsActivated())
	{
		return;
	}
	if (bSuccess)
	{
		DeactivateWidget();
	}
	else if (PressStartButton)
	{
		PressStartButton->SetIsEnabled(true);
	}
}

void UStartScreenWidget::SetListenForLogginInput(bool bShouldListen)
{
	if (CUS)
	{
		CUS->ListenForLoginKeyInput(bShouldListen ? PrimaryLoggingKeys : EmptyLoggingKeys, EmptyLoggingKeys, FCommonUserInitializeParams());
	}
}

void UStartScreenWidget::StopListening()
{
	if (CUS)
	{
		SetListenForLogginInput(false);
		CUS->OnUserInitializeComplete.RemoveDynamic(this, &ThisClass::OnUserInitializeComplete);
		CUS = nullptr;
	}
}

void UGameplayHUDLayout::NativeConstruct()
{
	Super::NativeConstruct();
	EscapeActionBinding.Unregister();
	EscapeActionBinding = RegisterUIActionBinding(FBindUIActionArgs(
		FUIActionTag::ConvertChecked(FGameplayTag::RequestGameplayTag(TEXT("UI.Action.Escape"))),
		false, FSimpleDelegate::CreateUObject(this, &ThisClass::HandleEscapeAction)));
}

void UGameplayHUDLayout::NativeDestruct()
{
	EscapeActionBinding.Unregister();
	Super::NativeDestruct();
}

void UGameplayHUDLayout::HandleEscapeAction()
{
	if (!EscapeMenuClass.IsNull() && GetOwningLocalPlayer())
	{
		UCommonUIExtensions::PushStreamedContentToLayer_ForPlayer(GetOwningLocalPlayer(), FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu")), EscapeMenuClass);
	}
}

UInGameMenuWidget::UInGameMenuWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InputConfig = EModularInputWidgetInputMode::Menu;
	bIsBackHandler = true;
}

void UInGameMenuWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (ResumeButton)
	{
		ResumeButton->OnClicked().AddUObject(this, &ThisClass::OnResumeClicked, ResumeButton.Get());
	}
	if (SettingsButton)
	{
		SettingsButton->OnClicked().AddUObject(this, &ThisClass::OnSettingsClicked, SettingsButton.Get());
	}
	if (ReturnToMainMenuButton)
	{
		ReturnToMainMenuButton->OnClicked().AddUObject(this, &ThisClass::OnReturnToMainMenuClicked, ReturnToMainMenuButton.Get());
	}
}

UWidget* UInGameMenuWidget::NativeGetDesiredFocusTarget() const
{
	if (UWidget* FocusTarget = Super::NativeGetDesiredFocusTarget())
	{
		return FocusTarget;
	}
	return ResumeButton.Get();
}

void UInGameMenuWidget::OnResumeClicked(UCommonButtonBase* Button)
{
	DeactivateWidget();
}

void UInGameMenuWidget::OnSettingsClicked(UCommonButtonBase* Button)
{
	if (SettingsScreenClass && GetOwningLocalPlayer())
	{
		UCommonUIExtensions::PushContentToLayer_ForPlayer(GetOwningLocalPlayer(), FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu")), SettingsScreenClass);
	}
}

void UInGameMenuWidget::OnReturnToMainMenuClicked(UCommonButtonBase* Button)
{
	if (UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(this))
	{
		if (UYanSessionManager* SessionManager = GameInstance->GetSubsystem<UYanSessionManager>())
		{
			SessionManager->ReturnToMainMenu();
		}
	}
}
