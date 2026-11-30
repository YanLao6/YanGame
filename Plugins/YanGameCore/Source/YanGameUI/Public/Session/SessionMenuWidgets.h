#pragma once

#include "Types/SlateEnums.h"
#include "YanSessionEntryWidgetBase.h"
#include "YanUserWidget.h"
#include "SessionMenuWidgets.generated.h"


class UButton;
class UEditableTextBox;
class UHostSessionWidget;
class UListView;
class UModularUserFacingExperienceDefinition;
class USearchSessionWidget;
class UTextBlock;
class UYanSessionManager;

/** 打开房间子页面，并在会话成功时结束前端流程。 */
UCLASS(Blueprintable)
class YANGAMEUI_API USessionMainMenuWidget : public UYanUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> HostButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> FindanJoinButton;

	UPROPERTY(EditDefaultsOnly, Category = "UI|SubPages")
	TSubclassOf<UHostSessionWidget> HostWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "UI|SubPages")
	TSubclassOf<USearchSessionWidget> SearchWidgetClass;

private:
	UFUNCTION()
	void OnHostButtonClicked();

	UFUNCTION()
	void OnFindAndJoinButtonClicked();

	UFUNCTION()
	void OnSessionCreatedForTravel(bool bSuccess, FText Message);

	UFUNCTION()
	void OnSessionJoinedForTravel(bool bSuccess, FText Message);

	void OpenSessionPage(TSubclassOf<UCommonActivatableWidget> PageClass);
	void TryCloseForTravel(bool bSuccess);

	UPROPERTY(Transient)
	TObjectPtr<UYanSessionManager> SessionManager;

	TWeakObjectPtr<UCommonActivatableWidget> SessionPage;
	bool bClosedForTravel = false;
};

/** 根据配置的 Experience 托管房间。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UHostSessionWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	UHostSessionWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual bool NativeOnHandleBackAction() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> HostButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> StatusText;

	UPROPERTY(EditDefaultsOnly, Category = "Session")
	TObjectPtr<UModularUserFacingExperienceDefinition> UserFacingExperienceDefinition;

private:
	UFUNCTION()
	void OnHostClicked();

	UFUNCTION()
	void OnSessionCreated(bool bSuccess, FText Message);

	UPROPERTY(Transient)
	TObjectPtr<UYanSessionManager> SessionManager;
};

/** 搜索公开房间、加入选中房间或按房间码加入。 */
UCLASS(Blueprintable)
class YANGAMEUI_API USearchSessionWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	USearchSessionWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual bool NativeOnHandleBackAction() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> SearchButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UButton> JoinButton;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UListView> SessionListView;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> StatusText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UEditableTextBox> RoomCodeInput;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> JoinByCodeButton;

private:
	UFUNCTION()
	void OnSearchClicked();

	UFUNCTION()
	void OnSearchCompleted(bool bSuccess, FText Message);

	UFUNCTION()
	void OnSessionSelected(UObject* Item, bool bIsSelected);

	UFUNCTION()
	void OnJoinClicked();

	UFUNCTION()
	void OnRoomCodeCommitted(const FText& Text, ETextCommit::Type CommitMethod);

	UFUNCTION()
	void OnJoinByCodeClicked();

	UFUNCTION()
	void OnSessionJoined(bool bSuccess, FText Message);

	bool HasRoomCodeControls() const;
	void SetButtonsEnabled(bool bEnabled);
	APlayerController* GetSessionPlayer() const;

	UPROPERTY(Transient)
	TObjectPtr<UYanSessionManager> SessionManager;

	bool bRequestPending = false;
};

/** 将房间搜索结果呈现在列表条目中。 */
UCLASS(Blueprintable)
class YANGAMEUI_API USessionResultEntryWidget : public UYanSessionEntryWidgetBase
{
	GENERATED_BODY()

protected:
	virtual void NativeOnListItemObjectSet(UObject* ListItemObject) override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> PlayerCountText;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> PingText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> DescriptionText;
};

