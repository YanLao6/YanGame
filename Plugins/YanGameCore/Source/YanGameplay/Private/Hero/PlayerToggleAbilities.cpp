#include "PlayerToggleAbilities.h"

#include "CommonActivatableWidget.h"
#include "CommonUIExtensions.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Hero/HeroPawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayerToggleAbilities)

void UPlayerToggleAbility::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData*)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo) || !Toggle())
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
	}
}

void UPlayerToggleAbility::InputReleased(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo)
{
	Super::InputReleased(Handle, ActorInfo, ActivationInfo);
	if (IsActive())
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
	}
}

bool UPlayerToggleAbility::ToggleWidget(TSubclassOf<UCommonActivatableWidget> WidgetClass, FGameplayTag LayerTag)
{
	if (!IsLocallyControlled())
	{
		return true;
	}
	if (ActiveWidget && ActiveWidget->IsActivated())
	{
		UCommonUIExtensions::PopContentFromLayer(ActiveWidget);
		ActiveWidget = nullptr;
		return true;
	}
	const APawn* Pawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	const ULocalPlayer* Player = Controller ? Controller->GetLocalPlayer() : nullptr;
	if (Player && WidgetClass && LayerTag.IsValid())
	{
		ActiveWidget = UCommonUIExtensions::PushContentToLayer_ForPlayer(Player, LayerTag, WidgetClass);
	}
	return true;
}

UToggleMapAbility::UToggleMapAbility()
	: MapLayerTag(FGameplayTag::RequestGameplayTag(TEXT("UI.Layer.Game")))
{
}

bool UToggleMapAbility::Toggle()
{
	return ToggleWidget(MapWidgetClass, MapLayerTag);
}

bool UToggleLoadoutAbility::Toggle()
{
	return ToggleWidget(SelectWidgetClass, SelectLayerTag);
}

bool UTogglePerspectiveAbility::Toggle()
{
	AHeroPawn* Pawn = Cast<AHeroPawn>(GetAvatarActorFromActorInfo());
	if (!Pawn)
	{
		return false;
	}
	Pawn->TogglePersonPerspective();
	return true;
}
