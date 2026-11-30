#include "Session/LobbyWidgets.h"

#include "Components/Border.h"
#include "Components/EditableTextBox.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "ModularTeamDisplayAsset.h"
#include "ModularTeamStatics.h"
#include "UI/ModularButtonBase.h"
#include "YanLobbyComponent.h"
#include "YanLobbyPlayerComponent.h"
#include "YanSessionManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LobbyWidgets)

#define LOCTEXT_NAMESPACE "LobbyWidgets"

namespace
{
	UYanSessionManager* GetLobbySessionManager(const UUserWidget* Widget)
	{
		UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(Widget);
		return GameInstance ? GameInstance->GetSubsystem<UYanSessionManager>() : nullptr;
	}

	APlayerState* GetLobbyOwningPlayerState(const UUserWidget* Widget)
	{
		const APlayerController* Player = Widget->GetOwningPlayer();
		return Player ? Player->GetPlayerState<APlayerState>() : nullptr;
	}

	void SetLobbyIndicator(UWidget* Widget, bool bShow)
	{
		if (Widget)
		{
			Widget->SetVisibility(bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		}
	}
}

void ULobbyPlayerRow::SetPlayer(APlayerState* PlayerState, bool bIsLocalPlayer)
{
	const UYanLobbyPlayerComponent* LobbyPlayer = UYanLobbyPlayerComponent::FindLobbyPlayer(PlayerState);
	if (NameText)
	{
		NameText->SetText(PlayerState ? FText::FromString(PlayerState->GetPlayerName()) : FText::GetEmpty());
		NameText->SetColorAndOpacity(FSlateColor(bIsLocalPlayer ? LocalPlayerColor : OtherPlayerColor));
	}
	SetLobbyIndicator(HostIcon, LobbyPlayer && LobbyPlayer->IsHost());
	SetLobbyIndicator(ReadyIcon, LobbyPlayer && LobbyPlayer->IsReady());
}

ULobbyTeamPanel::ULobbyTeamPanel(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	UnassignedTitle = LOCTEXT("Unassigned", "未分配");
}

void ULobbyTeamPanel::Refresh(const UYanLobbyComponent& Lobby)
{
	if (!bHeaderInitialized)
	{
		UModularTeamDisplayAsset* Display = TeamId >= 0 ? Lobby.GetTeamDisplayAsset(TeamId) : nullptr;
		if (TitleText)
		{
			FText Title = UnassignedTitle;
			if (TeamId >= 0)
			{
				Title = Display && !Display->TeamShortName.IsEmpty() ? Display->TeamShortName : FText::Format(LOCTEXT("Team", "队伍 {0}"), TeamId);
			}
			TitleText->SetText(Title);
		}
		if (HeaderBorder)
		{
			HeaderBorder->SetBrushColor(UModularTeamStatics::GetTeamColorWithFallback(Display, TEXT("TeamColor"), NeutralColor));
		}
		bHeaderInitialized = true;
	}

	const TArray<APlayerState*> Players = Lobby.GetPlayersInTeam(TeamId);
	if (CountText)
	{
		const int32 Capacity = Lobby.GetTeamCapacity();
		CountText->SetText(TeamId >= 0 && Capacity > 0 ? FText::Format(LOCTEXT("TeamCount", "{0}/{1}"), Players.Num(), Capacity) : FText::AsNumber(Players.Num()));
	}
	APlayerController* Controller = GetOwningPlayer();
	if (!PlayerList || !RowClass || !Controller)
	{
		return;
	}
	while (Rows.Num() < Players.Num())
	{
		ULobbyPlayerRow* Row = CreateWidget<ULobbyPlayerRow>(Controller, RowClass);
		if (!Row)
		{
			break;
		}
		PlayerList->AddChild(Row);
		Rows.Add(Row);
	}
	const APlayerState* LocalPlayer = GetLobbyOwningPlayerState(this);
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		if (Players.IsValidIndex(Index))
		{
			Rows[Index]->SetPlayer(Players[Index], Players[Index] == LocalPlayer);
			Rows[Index]->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		}
		else
		{
			Rows[Index]->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

FReply ULobbyTeamPanel::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	RequestJoin();
	return FReply::Handled();
}

void ULobbyTeamPanel::RequestJoin()
{
	UYanLobbyPlayerComponent* LocalPlayer = UYanLobbyPlayerComponent::FindLobbyPlayer(GetLobbyOwningPlayerState(this));
	if (LocalPlayer && LocalPlayer->GetTeamId() != TeamId)
	{
		LocalPlayer->RequestJoinTeam(TeamId);
	}
}

ULobbyWidget::ULobbyWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InputConfig = EModularInputWidgetInputMode::Menu;
	bIsBackHandler = true;
}

void ULobbyWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	const auto BindButton = [this](UCommonButtonBase* Button, void (ThisClass::*Handler)(UCommonButtonBase*))
	{
		if (Button)
		{
			Button->OnClicked().AddUObject(this, Handler, Button);
		}
	};
	BindButton(ReadyButton, &ThisClass::HandleReadyClicked);
	BindButton(StartMatchButton, &ThisClass::HandleStartMatchClicked);
	BindButton(LeaveTeamButton, &ThisClass::HandleLeaveTeamClicked);
	BindButton(LeaveRoomButton, &ThisClass::HandleLeaveRoomClicked);
	BindButton(CopyRoomCodeButton, &ThisClass::HandleCopyRoomCodeClicked);
	BindButton(InviteButton, &ThisClass::HandleInviteClicked);
	if (ChatInput)
	{
		ChatInput->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::HandleChatCommitted);
	}
}

void ULobbyWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SessionManager = GetLobbySessionManager(this);
	if (StartMatchButton)
	{
		StartMatchButton->SetVisibility(ESlateVisibility::Collapsed);
	}
	Refresh();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(RefreshTimer, this, &ThisClass::Refresh, FMath::Max(RefreshInterval, 0.05f), true);
	}
}

void ULobbyWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RefreshTimer);
	}
	SessionManager = nullptr;
	Super::NativeDestruct();
}

UWidget* ULobbyWidget::NativeGetDesiredFocusTarget() const
{
	if (UWidget* Focus = Super::NativeGetDesiredFocusTarget())
	{
		return Focus;
	}
	return ReadyButton.Get();
}

bool ULobbyWidget::NativeOnHandleBackAction()
{
	LeaveRoom();
	return true;
}

void ULobbyWidget::ToggleReady()
{
	if (UYanLobbyPlayerComponent* Player = GetLocalLobbyPlayer())
	{
		Player->RequestSetReady(!Player->IsReady());
	}
}

void ULobbyWidget::StartMatch()
{
	UYanLobbyComponent* Lobby = GetLobbyComponent();
	if (!Lobby || !Lobby->CanStartMatch())
	{
		ShowTransientStatus(LOCTEXT("CannotStart", "暂时无法开始：人数不足或正在进入对局"));
		return;
	}
	if (StartMatchButton)
	{
		StartMatchButton->SetIsEnabled(false);
	}
	ShowTransientStatus(LOCTEXT("Starting", "正在进入对局…"));
	Lobby->RequestStartMatch();
}

void ULobbyWidget::LeaveTeam()
{
	if (UnassignedPanel)
	{
		UnassignedPanel->RequestJoin();
	}
}

void ULobbyWidget::LeaveRoom()
{
	if (SessionManager)
	{
		SessionManager->ReturnToMainMenu();
	}
}

void ULobbyWidget::HandleReadyClicked(UCommonButtonBase* Button)
{
	ToggleReady();
}

void ULobbyWidget::HandleStartMatchClicked(UCommonButtonBase* Button)
{
	StartMatch();
}

void ULobbyWidget::HandleLeaveTeamClicked(UCommonButtonBase* Button)
{
	LeaveTeam();
}

void ULobbyWidget::HandleLeaveRoomClicked(UCommonButtonBase* Button)
{
	LeaveRoom();
}

void ULobbyWidget::HandleCopyRoomCodeClicked(UCommonButtonBase* Button)
{
	const FString Code = GetRoomCode();
	if (Code.IsEmpty())
	{
		ShowTransientStatus(LOCTEXT("NoRoomCode", "房间码尚未就绪"));
		return;
	}
	FPlatformApplicationMisc::ClipboardCopy(*Code);
	ShowTransientStatus(FText::Format(LOCTEXT("Copied", "房间码 {0} 已复制，发给朋友即可加入"), FText::FromString(Code)));
}

void ULobbyWidget::HandleInviteClicked(UCommonButtonBase* Button)
{
	if (!SessionManager || !SessionManager->ShowInviteUI(GetOwningPlayer()))
	{
		ShowTransientStatus(LOCTEXT("CannotInvite", "无法打开 Steam 邀请面板，请确认 Steam 已运行"));
	}
}

void ULobbyWidget::HandleChatCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	if (CommitMethod != ETextCommit::OnEnter)
	{
		return;
	}
	if (UYanLobbyPlayerComponent* Player = GetLocalLobbyPlayer(); Player && !Text.IsEmpty())
	{
		Player->SendChatMessage(Text.ToString());
	}
	if (ChatInput)
	{
		ChatInput->SetText(FText::GetEmpty());
	}
}

void ULobbyWidget::Refresh()
{
	RefreshRoomInfo();
	const UYanLobbyComponent* Lobby = GetLobbyComponent();
	const UYanLobbyPlayerComponent* Player = GetLocalLobbyPlayer();
	if (!Lobby || !Player)
	{
		SetStatus(LOCTEXT("Waiting", "正在等待大厅数据…"));
		return;
	}
	EnsureTeamPanels(*Lobby);
	if (UnassignedPanel)
	{
		UnassignedPanel->Refresh(*Lobby);
	}
	for (ULobbyTeamPanel* Panel : TeamPanels)
	{
		Panel->Refresh(*Lobby);
	}
	if (ReadyButton)
	{
		ReadyButton->SetButtonText(Player->IsReady() ? LOCTEXT("CancelReady", "取消准备") : LOCTEXT("Ready", "准备"));
	}
	if (LeaveTeamButton)
	{
		LeaveTeamButton->SetIsEnabled(Player->GetTeamId() >= 0);
	}
	if (StartMatchButton)
	{
		StartMatchButton->SetVisibility(Player->IsHost() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		StartMatchButton->SetIsEnabled(Player->IsHost() && Lobby->CanStartMatch());
	}
	RefreshChat(*Lobby);
	RefreshStatus(*Player);
}

void ULobbyWidget::RefreshRoomInfo()
{
	const FString Code = GetRoomCode();
	if (RoomCodeText)
	{
		RoomCodeText->SetText(FText::Format(LOCTEXT("RoomCode", "房间码  {0}"), FText::FromString(Code.IsEmpty() ? FString(TEXT("------")) : Code)));
	}
	if (CopyRoomCodeButton)
	{
		CopyRoomCodeButton->SetIsEnabled(!Code.IsEmpty());
	}
	if (InviteButton)
	{
		InviteButton->SetIsEnabled(SessionManager && SessionManager->CanInvite());
	}
	if (PlayerCountText)
	{
		const AGameStateBase* State = UGameplayStatics::GetGameState(this);
		const int32 Current = State ? State->PlayerArray.Num() : 0;
		const int32 Max = SessionManager ? SessionManager->GetCurrentMaxPlayers() : 0;
		PlayerCountText->SetText(Max > 0 ? FText::Format(LOCTEXT("PlayersAndMax", "玩家  {0}/{1}"), Current, Max) : FText::Format(LOCTEXT("Players", "玩家  {0}"), Current));
	}
}

void ULobbyWidget::EnsureTeamPanels(const UYanLobbyComponent& Lobby)
{
	APlayerController* Controller = GetOwningPlayer();
	if (!TeamPanels.IsEmpty() || !TeamPanelClass || !TeamPanelBox || !Controller)
	{
		return;
	}
	for (int32 TeamId : Lobby.GetTeamIds())
	{
		if (ULobbyTeamPanel* Panel = CreateWidget<ULobbyTeamPanel>(Controller, TeamPanelClass))
		{
			Panel->TeamId = TeamId;
			TeamPanelBox->AddChild(Panel);
			TeamPanels.Add(Panel);
		}
	}
}

void ULobbyWidget::RefreshChat(const UYanLobbyComponent& Lobby)
{
	if (!ChatLogText)
	{
		return;
	}
	const TArray<FYanLobbyChatMessage>& Messages = Lobby.GetChatMessages();
	const int32 Serial = Messages.IsEmpty() ? 0 : Messages.Last().Serial;
	if (Serial == LastChatSerial)
	{
		return;
	}
	LastChatSerial = Serial;
	FString Log;
	for (const FYanLobbyChatMessage& Message : Messages)
	{
		if (!Log.IsEmpty())
		{
			Log += TEXT("\n");
		}
		Log += Message.SenderName + TEXT(": ") + Message.Text;
	}
	ChatLogText->SetText(FText::FromString(Log));
	if (ChatScrollBox)
	{
		ChatScrollBox->ScrollToEnd();
	}
}

void ULobbyWidget::RefreshStatus(const UYanLobbyPlayerComponent& LocalPlayer)
{
	const UWorld* World = GetWorld();
	if (World && !TransientStatus.IsEmpty() && World->GetTimeSeconds() < TransientStatusUntil)
	{
		SetStatus(TransientStatus);
		return;
	}
	if (LocalPlayer.GetTeamId() < 0)
	{
		SetStatus(LocalPlayer.IsReady() ? LOCTEXT("ReadyToSpectate", "已准备，开局后将观战") : LOCTEXT("ChooseTeam", "双击队伍加入；不加入队伍的玩家开局后观战"));
	}
	else if (!LocalPlayer.IsReady())
	{
		SetStatus(LOCTEXT("ClickReady", "准备就绪后点击「准备」，全员准备后自动开局"));
	}
	else
	{
		SetStatus(LocalPlayer.IsHost() ? LOCTEXT("HostIsReady", "等待其他玩家准备，也可直接开始") : LOCTEXT("ClientIsReady", "已准备，等待其他玩家"));
	}
}

void ULobbyWidget::ShowTransientStatus(const FText& Message)
{
	TransientStatus = Message;
	if (const UWorld* World = GetWorld())
	{
		TransientStatusUntil = World->GetTimeSeconds() + 3.0;
	}
	SetStatus(Message);
}

void ULobbyWidget::SetStatus(const FText& Message)
{
	if (StatusText)
	{
		StatusText->SetText(Message);
	}
}

FString ULobbyWidget::GetRoomCode() const
{
	return SessionManager ? SessionManager->GetCurrentRoomCode() : FString();
}

UYanLobbyComponent* ULobbyWidget::GetLobbyComponent() const
{
	const AGameStateBase* State = UGameplayStatics::GetGameState(this);
	return State ? State->FindComponentByClass<UYanLobbyComponent>() : nullptr;
}

UYanLobbyPlayerComponent* ULobbyWidget::GetLocalLobbyPlayer() const
{
	return UYanLobbyPlayerComponent::FindLobbyPlayer(GetLobbyOwningPlayerState(this));
}

void URoomCodeJoinPanel::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (JoinButton)
	{
		JoinButton->OnClicked().AddUObject(this, &ThisClass::HandleJoinClicked, static_cast<UCommonButtonBase*>(JoinButton.Get()));
	}
	if (RoomCodeInput)
	{
		RoomCodeInput->OnTextCommitted.AddUniqueDynamic(this, &ThisClass::HandleRoomCodeCommitted);
	}
}

void URoomCodeJoinPanel::NativeConstruct()
{
	Super::NativeConstruct();
	SessionManager = GetLobbySessionManager(this);
	if (SessionManager)
	{
		SessionManager->OnSessionJoined.AddUniqueDynamic(this, &ThisClass::HandleSessionJoined);
	}
	SetJoining(false);
	SetStatus(FText::GetEmpty());
}

void URoomCodeJoinPanel::NativeDestruct()
{
	if (SessionManager)
	{
		SessionManager->OnSessionJoined.RemoveDynamic(this, &ThisClass::HandleSessionJoined);
		SessionManager = nullptr;
	}
	Super::NativeDestruct();
}

void URoomCodeJoinPanel::JoinByRoomCode()
{
	if (bJoining || !RoomCodeInput)
	{
		return;
	}
	APlayerController* Player = GetOwningPlayer();
	if (!SessionManager || !Player)
	{
		SetStatus(LOCTEXT("NoSessionService", "会话服务不可用"));
		return;
	}
	const FString Code = RoomCodeInput->GetText().ToString();
	SetJoining(true);
	SetStatus(LOCTEXT("JoiningByCode", "正在查找房间…"));
	SessionManager->JoinSessionByRoomCode(Player, Code);
}

void URoomCodeJoinPanel::HandleJoinClicked(UCommonButtonBase* Button)
{
	JoinByRoomCode();
}

void URoomCodeJoinPanel::HandleRoomCodeCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	if (CommitMethod == ETextCommit::OnEnter)
	{
		JoinByRoomCode();
	}
}

void URoomCodeJoinPanel::HandleSessionJoined(bool bSuccess, FText Message)
{
	if (bJoining)
	{
		SetStatus(Message);
		if (!bSuccess)
		{
			SetJoining(false);
		}
	}
}

void URoomCodeJoinPanel::SetJoining(bool bInJoining)
{
	bJoining = bInJoining;
	if (JoinButton)
	{
		JoinButton->SetIsEnabled(!bJoining);
	}
	if (RoomCodeInput)
	{
		RoomCodeInput->SetIsEnabled(!bJoining);
	}
}

void URoomCodeJoinPanel::SetStatus(const FText& Message)
{
	if (StatusText)
	{
		StatusText->SetText(Message);
	}
}

#undef LOCTEXT_NAMESPACE
