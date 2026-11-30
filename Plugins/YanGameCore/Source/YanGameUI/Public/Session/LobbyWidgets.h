#pragma once

#include "TimerManager.h"
#include "Types/SlateEnums.h"
#include "YanUserWidget.h"
#include "LobbyWidgets.generated.h"


class APlayerState;
class UBorder;
class UEditableTextBox;
class UModularButtonBase;
class UPanelWidget;
class UScrollBox;
class UTextBlock;
class UYanLobbyComponent;
class UYanLobbyPlayerComponent;
class UYanSessionManager;

/** 呈现单个大厅玩家的名称、房主标记和就绪状态。 */
UCLASS(Blueprintable)
class YANGAMEUI_API ULobbyPlayerRow : public UUserWidget
{
	GENERATED_BODY()

public:
	/** 更新此行对应的玩家。 */
	void SetPlayer(APlayerState* PlayerState, bool bIsLocalPlayer);

protected:
	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> NameText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UWidget> HostIcon;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UWidget> ReadyIcon;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby")
	FLinearColor LocalPlayerColor = FLinearColor(1.0f, 0.8f, 0.25f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Lobby")
	FLinearColor OtherPlayerColor = FLinearColor::White;
};

/** 呈现一个队伍，并允许本机玩家请求加入。 */
UCLASS(Blueprintable)
class YANGAMEUI_API ULobbyTeamPanel : public UUserWidget
{
	GENERATED_BODY()

public:
	ULobbyTeamPanel(const FObjectInitializer& ObjectInitializer);

	/** 依据大厅状态刷新队伍头和玩家行。 */
	void Refresh(const UYanLobbyComponent& Lobby);

	/** 请求加入本面板所代表的队伍。 */
	UFUNCTION(BlueprintCallable, Category = "Lobby")
	void RequestJoin();

	int32 TeamId = INDEX_NONE;

protected:
	virtual FReply NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> TitleText;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> PlayerList;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> CountText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UBorder> HeaderBorder;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby")
	TSubclassOf<ULobbyPlayerRow> RowClass;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby")
	FText UnassignedTitle;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby")
	FLinearColor NeutralColor = FLinearColor(0.12f, 0.14f, 0.18f, 0.9f);

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<ULobbyPlayerRow>> Rows;

	bool bHeaderInitialized = false;
};

/** 管理开局前选队、准备、邀请和聊天的本地界面。 */
UCLASS(Blueprintable)
class YANGAMEUI_API ULobbyWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	ULobbyWidget(const FObjectInitializer& ObjectInitializer);

	/** 切换本机玩家的准备状态。 */
	UFUNCTION(BlueprintCallable, Category = "Lobby")
	void ToggleReady();

	/** 由房主请求开始对局。 */
	UFUNCTION(BlueprintCallable, Category = "Lobby")
	void StartMatch();

	/** 回到未分配区。 */
	UFUNCTION(BlueprintCallable, Category = "Lobby")
	void LeaveTeam();

	/** 清理会话并回到前端。 */
	UFUNCTION(BlueprintCallable, Category = "Lobby")
	void LeaveRoom();

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual UWidget* NativeGetDesiredFocusTarget() const override;
	virtual bool NativeOnHandleBackAction() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<ULobbyTeamPanel> UnassignedPanel;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> TeamPanelBox;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UModularButtonBase> ReadyButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UModularButtonBase> StartMatchButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UModularButtonBase> LeaveTeamButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UModularButtonBase> LeaveRoomButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> RoomCodeText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UModularButtonBase> CopyRoomCodeButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UModularButtonBase> InviteButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> PlayerCountText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> StatusText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> ChatLogText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UScrollBox> ChatScrollBox;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UEditableTextBox> ChatInput;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby")
	TSubclassOf<ULobbyTeamPanel> TeamPanelClass;

	UPROPERTY(EditDefaultsOnly, Category = "Lobby", meta = (ClampMin = "0.05"))
	float RefreshInterval = 0.25f;

private:
	UFUNCTION()
	void HandleReadyClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleStartMatchClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleLeaveTeamClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleLeaveRoomClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleCopyRoomCodeClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleInviteClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleChatCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	UFUNCTION()
	void Refresh();

	void EnsureTeamPanels(const UYanLobbyComponent& Lobby);
	void RefreshRoomInfo();
	void RefreshChat(const UYanLobbyComponent& Lobby);
	void RefreshStatus(const UYanLobbyPlayerComponent& LocalPlayer);
	void ShowTransientStatus(const FText& Message);
	void SetStatus(const FText& Message);
	FString GetRoomCode() const;
	UYanLobbyComponent* GetLobbyComponent() const;
	UYanLobbyPlayerComponent* GetLocalLobbyPlayer() const;

	UPROPERTY(Transient)
	TObjectPtr<UYanSessionManager> SessionManager;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULobbyTeamPanel>> TeamPanels;

	FTimerHandle RefreshTimer;
	FText TransientStatus;
	double TransientStatusUntil = 0.0;
	int32 LastChatSerial = 0;
};

/** 独立的房间码输入与加入控件，供前端组合使用。 */
UCLASS(Blueprintable)
class YANGAMEUI_API URoomCodeJoinPanel : public UUserWidget
{
	GENERATED_BODY()

public:
	/** 读取当前输入并发起凭码加入。 */
	UFUNCTION(BlueprintCallable, Category = "Session")
	void JoinByRoomCode();

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UEditableTextBox> RoomCodeInput;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UModularButtonBase> JoinButton;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> StatusText;

private:
	UFUNCTION()
	void HandleJoinClicked(UCommonButtonBase* Button);

	UFUNCTION()
	void HandleRoomCodeCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	UFUNCTION()
	void HandleSessionJoined(bool bSuccess, FText Message);

	void SetJoining(bool bInJoining);
	void SetStatus(const FText& Message);

	UPROPERTY(Transient)
	TObjectPtr<UYanSessionManager> SessionManager;

	bool bJoining = false;
};

