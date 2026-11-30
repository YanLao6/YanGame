#include "Session/SessionMenuWidgets.h"

#include "CommonUIExtensions.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/ListView.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "GameMode/ModularUserFacingExperienceDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "YanLoadingScreenSubsystem.h"
#include "YanSessionManager.h"
#include "YanSessionSearchResultData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SessionMenuWidgets)

#define LOCTEXT_NAMESPACE "SessionMenuWidgets"

void USessionMainMenuWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (HostButton)
	{
		HostButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnHostButtonClicked);
	}
	if (FindanJoinButton)
	{
		FindanJoinButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnFindAndJoinButtonClicked);
	}
}

void USessionMainMenuWidget::NativeConstruct()
{
	Super::NativeConstruct();
	bClosedForTravel = false;
	UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(this);
	SessionManager = GameInstance ? GameInstance->GetSubsystem<UYanSessionManager>() : nullptr;
	if (SessionManager)
	{
		SessionManager->OnSessionCreated.AddUniqueDynamic(this, &ThisClass::OnSessionCreatedForTravel);
		SessionManager->OnSessionJoined.AddUniqueDynamic(this, &ThisClass::OnSessionJoinedForTravel);
	}
}

void USessionMainMenuWidget::NativeDestruct()
{
	if (SessionManager)
	{
		SessionManager->OnSessionCreated.RemoveDynamic(this, &ThisClass::OnSessionCreatedForTravel);
		SessionManager->OnSessionJoined.RemoveDynamic(this, &ThisClass::OnSessionJoinedForTravel);
		SessionManager = nullptr;
	}
	SessionPage.Reset();
	Super::NativeDestruct();
}

void USessionMainMenuWidget::OnHostButtonClicked()
{
	OpenSessionPage(HostWidgetClass);
}

void USessionMainMenuWidget::OnFindAndJoinButtonClicked()
{
	OpenSessionPage(SearchWidgetClass);
}

void USessionMainMenuWidget::OpenSessionPage(TSubclassOf<UCommonActivatableWidget> PageClass)
{
	if (PageClass && GetOwningLocalPlayer())
	{
		SessionPage = UCommonUIExtensions::PushContentToLayer_ForPlayer(GetOwningLocalPlayer(), FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Menu")), PageClass);
	}
}

void USessionMainMenuWidget::OnSessionCreatedForTravel(bool bSuccess, FText Message)
{
	TryCloseForTravel(bSuccess);
}

void USessionMainMenuWidget::OnSessionJoinedForTravel(bool bSuccess, FText Message)
{
	TryCloseForTravel(bSuccess);
}

void USessionMainMenuWidget::TryCloseForTravel(bool bSuccess)
{
	if (!bSuccess || bClosedForTravel)
	{
		return;
	}
	bClosedForTravel = true;
	UCommonActivatableWidget* ActivePage = SessionPage.Get();
	SessionPage.Reset();
	if (ActivePage)
	{
		ActivePage->DeactivateWidget();
	}
	DeactivateWidget();
}

UHostSessionWidget::UHostSessionWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bIsBackHandler = true;
	bIsBackActionDisplayedInActionBar = true;
}

void UHostSessionWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (HostButton)
	{
		HostButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnHostClicked);
	}
}

void UHostSessionWidget::NativeConstruct()
{
	Super::NativeConstruct();
	UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(this);
	SessionManager = GameInstance ? GameInstance->GetSubsystem<UYanSessionManager>() : nullptr;
	if (SessionManager)
	{
		SessionManager->OnSessionCreated.AddUniqueDynamic(this, &ThisClass::OnSessionCreated);
	}
	if (HostButton)
	{
		HostButton->SetIsEnabled(true);
	}
}

void UHostSessionWidget::NativeDestruct()
{
	if (SessionManager)
	{
		SessionManager->OnSessionCreated.RemoveDynamic(this, &ThisClass::OnSessionCreated);
		SessionManager = nullptr;
	}
	Super::NativeDestruct();
}

bool UHostSessionWidget::NativeOnHandleBackAction()
{
	DeactivateWidget();
	return true;
}

void UHostSessionWidget::OnHostClicked()
{
	if (!SessionManager)
	{
		OnSessionCreated(false, LOCTEXT("NoManager", "错误：YanSessionManager 不可用"));
		return;
	}
	if (!UserFacingExperienceDefinition)
	{
		OnSessionCreated(false, LOCTEXT("NoExperience", "错误：未配置 ExperienceDefinition"));
		return;
	}
	APlayerController* Player = GetOwningPlayer();
	if (!Player)
	{
		OnSessionCreated(false, LOCTEXT("NoController", "错误：无法获取 PlayerController"));
		return;
	}
	if (StatusText)
	{
		StatusText->SetText(LOCTEXT("Hosting", "正在创建房间…"));
	}
	if (HostButton)
	{
		HostButton->SetIsEnabled(false);
	}
	if (UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(this))
	{
		if (UYanLoadingScreenSubsystem* LoadingScreen = GameInstance->GetSubsystem<UYanLoadingScreenSubsystem>())
		{
			LoadingScreen->PrepareLoadingScreenForExperience(UserFacingExperienceDefinition->LoadingScreenWidget);
		}
	}
	SessionManager->HostSession(Player, UserFacingExperienceDefinition);
}

void UHostSessionWidget::OnSessionCreated(bool bSuccess, FText Message)
{
	if (StatusText)
	{
		StatusText->SetText(Message);
	}
	if (!bSuccess && HostButton)
	{
		HostButton->SetIsEnabled(true);
	}
}

USearchSessionWidget::USearchSessionWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bIsBackHandler = true;
	bIsBackActionDisplayedInActionBar = true;
}

void USearchSessionWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (SearchButton)
	{
		SearchButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnSearchClicked);
	}
	if (JoinButton)
	{
		JoinButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnJoinClicked);
	}
	if (SessionListView)
	{
		SessionListView->OnItemSelectionChanged().AddWeakLambda(this, [this](UObject* Item)
		{
			OnSessionSelected(Item, Item != nullptr);
		});
	}
	if (HasRoomCodeControls())
	{
		JoinByCodeButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnJoinByCodeClicked);
		RoomCodeInput->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::OnRoomCodeCommitted);
	}
}

void USearchSessionWidget::NativeConstruct()
{
	Super::NativeConstruct();
	UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(this);
	SessionManager = GameInstance ? GameInstance->GetSubsystem<UYanSessionManager>() : nullptr;
	if (SessionManager)
	{
		SessionManager->OnSearchCompleted.AddUniqueDynamic(this, &ThisClass::OnSearchCompleted);
		SessionManager->OnSessionJoined.AddUniqueDynamic(this, &ThisClass::OnSessionJoined);
	}
	SetButtonsEnabled(true);
}

void USearchSessionWidget::NativeDestruct()
{
	if (SessionManager)
	{
		SessionManager->OnSearchCompleted.RemoveDynamic(this, &ThisClass::OnSearchCompleted);
		SessionManager->OnSessionJoined.RemoveDynamic(this, &ThisClass::OnSessionJoined);
		SessionManager = nullptr;
	}
	Super::NativeDestruct();
}

bool USearchSessionWidget::NativeOnHandleBackAction()
{
	DeactivateWidget();
	return true;
}

APlayerController* USearchSessionWidget::GetSessionPlayer() const
{
	if (bRequestPending)
	{
		return nullptr;
	}
	APlayerController* Player = GetOwningPlayer();
	if ((!SessionManager || !Player) && StatusText)
	{
		StatusText->SetText(!SessionManager ? LOCTEXT("NoManager", "错误：YanSessionManager 不可用") : LOCTEXT("NoController", "错误：无法获取 PlayerController"));
	}
	return SessionManager ? Player : nullptr;
}

void USearchSessionWidget::OnSearchClicked()
{
	if (APlayerController* Player = GetSessionPlayer())
	{
		if (SessionListView)
		{
			SessionListView->ClearListItems();
		}
		SetButtonsEnabled(false);
		if (StatusText)
		{
			StatusText->SetText(LOCTEXT("Searching", "正在搜索房间…"));
		}
		SessionManager->FindSessions(Player);
	}
}

void USearchSessionWidget::OnSearchCompleted(bool bSuccess, FText Message)
{
	if (StatusText)
	{
		StatusText->SetText(Message);
	}
	if (bSuccess && SessionManager && SessionListView)
	{
		SessionListView->SetListItems(SessionManager->CachedResults);
	}
	SetButtonsEnabled(true);
}

void USearchSessionWidget::OnSessionSelected(UObject* Item, bool bIsSelected)
{
	if (JoinButton)
	{
		JoinButton->SetIsEnabled(!bRequestPending && SessionListView && SessionListView->GetSelectedItem());
	}
}

void USearchSessionWidget::OnJoinClicked()
{
	if (APlayerController* Player = GetSessionPlayer())
	{
		UYanSessionSearchResultData* SelectedData = SessionListView ? SessionListView->GetSelectedItem<UYanSessionSearchResultData>() : nullptr;
		if (StatusText)
		{
			StatusText->SetText(SelectedData ? LOCTEXT("Joining", "正在加入房间…") : LOCTEXT("SelectRoom", "请先选中一个房间"));
		}
		if (SelectedData)
		{
			SetButtonsEnabled(false);
			SessionManager->JoinSessionByData(Player, SelectedData);
		}
	}
}

void USearchSessionWidget::OnRoomCodeCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	if (CommitMethod == ETextCommit::OnEnter)
	{
		OnJoinByCodeClicked();
	}
}

void USearchSessionWidget::OnJoinByCodeClicked()
{
	if (!HasRoomCodeControls())
	{
		return;
	}
	if (APlayerController* Player = GetSessionPlayer())
	{
		const FString RoomCode = RoomCodeInput->GetText().ToString();
		if (StatusText)
		{
			StatusText->SetText(LOCTEXT("SearchingByCode", "正在按房间码查找房间…"));
		}
		SetButtonsEnabled(false);
		SessionManager->JoinSessionByRoomCode(Player, RoomCode);
	}
}

void USearchSessionWidget::OnSessionJoined(bool bSuccess, FText Message)
{
	if (StatusText)
	{
		StatusText->SetText(Message);
	}
	if (!bSuccess)
	{
		SetButtonsEnabled(true);
	}
}

bool USearchSessionWidget::HasRoomCodeControls() const
{
	return RoomCodeInput && JoinByCodeButton;
}

void USearchSessionWidget::SetButtonsEnabled(bool bEnabled)
{
	bRequestPending = !bEnabled;
	if (SearchButton)
	{
		SearchButton->SetIsEnabled(bEnabled);
	}
	OnSessionSelected(nullptr, false);
	if (HasRoomCodeControls())
	{
		JoinByCodeButton->SetIsEnabled(bEnabled);
		RoomCodeInput->SetIsEnabled(bEnabled);
	}
}

void USessionResultEntryWidget::NativeOnListItemObjectSet(UObject* ListItemObject)
{
	if (const UYanSessionSearchResultData* Data = Cast<UYanSessionSearchResultData>(ListItemObject))
	{
		if (PlayerCountText)
		{
			PlayerCountText->SetText(Data->GetPlayerCountText());
		}
		if (PingText)
		{
			PingText->SetText(Data->GetPingText());
		}
		if (DescriptionText)
		{
			DescriptionText->SetText(Data->GetDescriptionText());
		}
	}
	Super::NativeOnListItemObjectSet(ListItemObject);
}

#undef LOCTEXT_NAMESPACE
