#include "Spectate/SpectateWidget.h"

#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "GameplayWidgetBindings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SpectateWidget)

#define LOCTEXT_NAMESPACE "SpectateWidget"

USpectateWidget::USpectateWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	FreeCameraLabel = LOCTEXT("FreeCamera", "自由视角");
	HintLabel = LOCTEXT("Hint", "Q/E 切换目标  ·  F 自由视角  ·  V 退出观战");
}

void USpectateWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (HintText)
	{
		HintText->SetText(HintLabel);
	}
	RefreshTargetName();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(UpdateTimer, this, &ThisClass::RefreshTargetName, FMath::Max(UpdateInterval, 0.05f), true);
	}
}

void USpectateWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(UpdateTimer);
	}
	Super::NativeDestruct();
}

void USpectateWidget::RefreshTargetName()
{
	if (!TargetNameText)
	{
		return;
	}
	GameplayWidgetBindings::FCall Call(GetOwningPlayer(), TEXT("GetSpectateTargetPlayerState"));
	if (const FObjectPropertyBase* Return = Call.Find<FObjectPropertyBase>(TEXT("ReturnValue")))
	{
		Call.Invoke();
		const APlayerState* Target = Cast<APlayerState>(Return->GetObjectPropertyValue_InContainer(Call.Data()));
		TargetNameText->SetText(Target ? FText::FromString(Target->GetPlayerName()) : FreeCameraLabel);
	}
}

#undef LOCTEXT_NAMESPACE
