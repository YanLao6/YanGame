#include "PlayerToggleAbilities.h"

#include "Camera/CameraStateComponent.h"
#include "CommonActivatableWidget.h"
#include "CommonUIExtensions.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Player/YanPlayerController.h"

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

UTogglePerspectiveAbility::UTogglePerspectiveAbility()
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalOnly;
}

bool UTogglePerspectiveAbility::Toggle()
{
	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(GetAvatarActorFromActorInfo());
	if (!CameraState)
	{
		return false;
	}

	CameraState->TogglePreferredPerspective();
	return true;
}

UEnterSpectateAbility::UEnterSpectateAbility()
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalOnly;
}

void UEnterSpectateAbility::ActivateAbility(
	FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/false, /*bWasCancelled=*/true);
		return;
	}

	if (IsLocallyControlled())
	{
		if (AYanPlayerController* PC = ActorInfo ? Cast<AYanPlayerController>(ActorInfo->PlayerController.Get()) : nullptr)
		{
			if (!PC->IsSpectating())
			{
				PC->EnterSpectate();
			}
			else
			{
				PC->LeaveSpectate();
			}
		}
	}

	EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/false, /*bWasCancelled=*/false);
}
