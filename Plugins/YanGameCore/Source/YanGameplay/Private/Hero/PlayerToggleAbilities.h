#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "PlayerToggleAbilities.generated.h"

class UCommonActivatableWidget;

/** 提交一次输入，在松开时结束该次激活。 */
UCLASS(Abstract, Blueprintable)
class UPlayerToggleAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void InputReleased(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo) override;
	virtual bool Toggle() PURE_VIRTUAL(UPlayerToggleAbility::Toggle, return false;);
	bool         ToggleWidget(TSubclassOf<UCommonActivatableWidget> WidgetClass, FGameplayTag LayerTag);

private:
	UPROPERTY(Transient)
	TObjectPtr<UCommonActivatableWidget> ActiveWidget;
};

UCLASS(Blueprintable)
class UToggleMapAbility : public UPlayerToggleAbility
{
	GENERATED_BODY()

public:
	UToggleMapAbility();

protected:
	virtual bool Toggle() override;

	UPROPERTY(EditDefaultsOnly, Category = "Map")
	TSubclassOf<UCommonActivatableWidget> MapWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "Map", meta = (Categories = "UI.Layer"))
	FGameplayTag MapLayerTag;
};

UCLASS(Blueprintable)
class UToggleLoadoutAbility : public UPlayerToggleAbility
{
	GENERATED_BODY()

protected:
	virtual bool Toggle() override;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout")
	TSubclassOf<UCommonActivatableWidget> SelectWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "Loadout", meta = (Categories = "UI.Layer"))
	FGameplayTag SelectLayerTag;
};

UCLASS(Blueprintable)
class UTogglePerspectiveAbility : public UPlayerToggleAbility
{
	GENERATED_BODY()

public:
	UTogglePerspectiveAbility();

protected:
	virtual bool Toggle() override;
};

/** 主动进入观战模式能力；由输入触发，解除当前角色控制并交由观战系统接管。 */
UCLASS(Blueprintable)
class UEnterSpectateAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UEnterSpectateAbility();

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
};
