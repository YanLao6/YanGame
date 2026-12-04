#include "Spectate/SpectateWidget.h"

#include "Components/TextBlock.h"
#include "GameFramework/PlayerController.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpectateWidget)

#define LOCTEXT_NAMESPACE "SpectateWidget"

USpectateWidget::USpectateWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	FreeCameraLabel = LOCTEXT("FreeCamera", "自由飞行");
	HintLabel = LOCTEXT("Hint", "Q/E 切换目标  ·  C 切换模式  ·  F 自由视角  ·  滚轮调距/调速  ·  V 退出观战");
}

void USpectateWidget::NativeConstruct()
{
	Super::NativeConstruct();

	if (HintText)
	{
		HintText->SetText(HintLabel);
	}

	if (APlayerController* OwningPC = GetOwningPlayer())
	{
		if (ISpectateStatusSource* StatusSource = Cast<ISpectateStatusSource>(OwningPC))
		{
			BoundStatusSourceObject = OwningPC;
			StatusChangedHandle = StatusSource->GetOnSpectateDisplayStatusChanged().AddUObject(this, &ThisClass::HandleSpectateStatusChanged);
			ApplySpectateStatus(StatusSource->GetSpectateDisplayStatus());
		}
	}
}

void USpectateWidget::NativeDestruct()
{
	if (UObject* SourceObj = BoundStatusSourceObject.Get())
	{
		if (ISpectateStatusSource* StatusSource = Cast<ISpectateStatusSource>(SourceObj))
		{
			StatusSource->GetOnSpectateDisplayStatusChanged().Remove(StatusChangedHandle);
		}
	}
	StatusChangedHandle.Reset();
	BoundStatusSourceObject.Reset();

	Super::NativeDestruct();
}

void USpectateWidget::HandleSpectateStatusChanged(const FSpectateDisplayStatus& NewStatus)
{
	ApplySpectateStatus(NewStatus);
}

void USpectateWidget::ApplySpectateStatus(const FSpectateDisplayStatus& Status)
{
	if (TargetNameText)
	{
		TargetNameText->SetText(!Status.TargetPlayerName.IsEmpty()
			? FText::FromString(Status.TargetPlayerName)
			: FreeCameraLabel);
	}

	if (SpectateModeText)
	{
		SpectateModeText->SetText(Status.SpectateModeLabel);
	}

	if (PerspectiveModeText)
	{
		PerspectiveModeText->SetText(Status.PerspectiveLabel);
	}

	if (ActiveShotText)
	{
		ActiveShotText->SetText(Status.ActiveShotLabel);
		ActiveShotText->SetVisibility(Status.ActiveShotLabel.IsEmpty()
			? ESlateVisibility::Collapsed
			: ESlateVisibility::HitTestInvisible);
	}

	K2_OnSpectateStatusUpdated(Status);
}

#undef LOCTEXT_NAMESPACE
