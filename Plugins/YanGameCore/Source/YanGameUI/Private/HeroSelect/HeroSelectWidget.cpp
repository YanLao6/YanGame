#include "HeroSelect/HeroSelectWidget.h"

#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HeroCatalog.h"
#include "HeroSelectionBoardComponent.h"
#include "HeroSelectionComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HeroSelectWidget)

#define LOCTEXT_NAMESPACE "HeroSelectWidget"

UHeroSelectWidget::UHeroSelectWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InputConfig = EModularInputWidgetInputMode::Menu;
	ConfirmLabel = LOCTEXT("Confirm", "确认");
	CancelReadyLabel = LOCTEXT("CancelReady", "取消确认");
}

void UHeroSelectWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (Hero0Button)
	{
		Hero0Button->OnClicked.AddUniqueDynamic(this, &ThisClass::OnHero0Clicked);
	}
	if (Hero1Button)
	{
		Hero1Button->OnClicked.AddUniqueDynamic(this, &ThisClass::OnHero1Clicked);
	}
	if (ConfirmButton)
	{
		ConfirmButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OnConfirmClicked);
	}
}

void UHeroSelectWidget::NativeConstruct()
{
	Super::NativeConstruct();
	PollBoard();
	if (!SelectionBoard.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(RetryTimer, this, &ThisClass::PollBoard, FMath::Max(BoardRetryInterval, 0.05f), true);
		}
	}
}

void UHeroSelectWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RetryTimer);
	}
	SetSelectionBoard(nullptr);
	Super::NativeDestruct();
}

void UHeroSelectWidget::OnHero0Clicked()
{
	if (UHeroSelectionComponent* Selection = GetSelectionComponent())
	{
		Selection->RequestSelectHeroByIndex(0);
	}
}

void UHeroSelectWidget::OnHero1Clicked()
{
	if (UHeroSelectionComponent* Selection = GetSelectionComponent())
	{
		Selection->RequestSelectHeroByIndex(1);
	}
}

void UHeroSelectWidget::OnConfirmClicked()
{
	if (UHeroSelectionComponent* Selection = GetSelectionComponent())
	{
		Selection->RequestSetReady(!Selection->IsReady());
	}
}

UHeroSelectionComponent* UHeroSelectWidget::GetSelectionComponent() const
{
	const APlayerController* Controller = GetOwningPlayer();
	return Controller ? Controller->FindComponentByClass<UHeroSelectionComponent>() : nullptr;
}

void UHeroSelectWidget::SetSelectionBoard(UHeroSelectionBoardComponent* Board)
{
	if (UHeroSelectionBoardComponent* PreviousBoard = SelectionBoard.Get())
	{
		PreviousBoard->OnBoardChanged.RemoveDynamic(this, &ThisClass::OnBoardChanged);
	}
	SelectionBoard = Board;
	if (Board)
	{
		Board->OnBoardChanged.AddUniqueDynamic(this, &ThisClass::OnBoardChanged);
	}
}

void UHeroSelectWidget::PollBoard()
{
	const UHeroSelectionComponent* Selection = GetSelectionComponent();
	RefreshHeroNames(Selection);
	if (UHeroSelectionBoardComponent* Board = Selection ? Selection->GetSelectionBoard() : nullptr)
	{
		SetSelectionBoard(Board);
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(RetryTimer);
		}
	}
	Refresh();
}

void UHeroSelectWidget::OnBoardChanged()
{
	Refresh();
}

void UHeroSelectWidget::RefreshHeroNames(const UHeroSelectionComponent* Selection)
{
	if (const UHeroCatalog* Catalog = Selection ? Selection->GetHeroCatalog() : nullptr)
	{
		if (Hero0NameText && Catalog->Heroes.IsValidIndex(0))
		{
			Hero0NameText->SetText(Catalog->Heroes[0].DisplayName);
		}
		if (Hero1NameText && Catalog->Heroes.IsValidIndex(1))
		{
			Hero1NameText->SetText(Catalog->Heroes[1].DisplayName);
		}
	}
}

void UHeroSelectWidget::Refresh()
{
	const UHeroSelectionComponent* Selection = GetSelectionComponent();
	const bool bReady = Selection && Selection->IsReady();
	const int32 SelectedIndex = Selection ? Selection->GetSelectedHeroIndex() : INDEX_NONE;
	if (Hero0Button)
	{
		Hero0Button->SetIsEnabled(Selection && !bReady && !Selection->IsHeroIndexTakenByOther(0));
	}
	if (Hero1Button)
	{
		Hero1Button->SetIsEnabled(Selection && !bReady && !Selection->IsHeroIndexTakenByOther(1));
	}
	if (ConfirmButton)
	{
		ConfirmButton->SetIsEnabled(SelectedIndex >= 0);
	}
	if (ConfirmButtonText)
	{
		ConfirmButtonText->SetText(bReady ? CancelReadyLabel : ConfirmLabel);
	}
	if (!StatusText)
	{
		return;
	}
	const UHeroSelectionBoardComponent* Board = SelectionBoard.Get();
	if (!Selection || !Board)
	{
		StatusText->SetText(LOCTEXT("Waiting", "正在等待大厅数据…"));
		return;
	}
	const int32 ActiveCount = Board->GetActivePlayerCount();
	const int32 RequiredCount = Board->GetRequiredPlayerCount();
	if (ActiveCount < RequiredCount)
	{
		StatusText->SetText(FText::Format(LOCTEXT("WaitingForPlayers", "等待其他玩家加入 {0}/{1}"), ActiveCount, RequiredCount));
	}
	else if (bReady)
	{
		StatusText->SetText(FText::Format(LOCTEXT("WaitingForReady", "等待其他玩家确认 {0}/{1}"), Board->GetReadyPlayerCount(), ActiveCount));
	}
	else
	{
		StatusText->SetText(SelectedIndex >= 0 ? LOCTEXT("ConfirmHero", "点击确认进入对局") : LOCTEXT("ChooseHero", "请选择一名角色"));
	}
}

#undef LOCTEXT_NAMESPACE
