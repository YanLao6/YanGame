#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "TimerManager.h"
#include "WheelInputAbilities.generated.h"

class UCommonActivatableWidget;
class UItemSelectionWheelWidget;
class URadialSelectionWidget;
class UYanTechniqueComponent;

/** 把短按和长按分流，并管理本地轮盘的生命周期。 */
UCLASS(Abstract, Blueprintable)
class UWheelInputAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UWheelInputAbility();

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void InputReleased(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;

	virtual void OpenWheel() PURE_VIRTUAL(UWheelInputAbility::OpenWheel, );
	virtual void ConfirmWheel(UCommonActivatableWidget* Wheel) PURE_VIRTUAL(UWheelInputAbility::ConfirmWheel, );
	virtual void HandleTap() PURE_VIRTUAL(UWheelInputAbility::HandleTap, );
	UCommonActivatableWidget* PushWheel(TSubclassOf<UCommonActivatableWidget> WidgetClass) const;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel", meta = (ClampMin = "0"))
	float HoldThreshold = 0.1f;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel", meta = (Categories = "UI.Layer"))
	FGameplayTag WheelLayerTag;

	UPROPERTY(Transient)
	TObjectPtr<UCommonActivatableWidget> ActiveWheel;

private:
	void ClearHoldTimer();
	FTimerHandle HoldTimer;
};

UCLASS(Blueprintable)
class UItemWheelInputAbility : public UWheelInputAbility
{
	GENERATED_BODY()

public:
	UItemWheelInputAbility();

protected:
	virtual void OpenWheel() override;
	virtual void ConfirmWheel(UCommonActivatableWidget* Wheel) override;
	virtual void HandleTap() override;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel")
	TSubclassOf<UItemSelectionWheelWidget> WheelWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel", meta = (Categories = "Event.QuickBar.SetSlot"))
	FGameplayTag SetSlotEventTag;
};

UCLASS(Blueprintable)
class UTechniqueWheelInputAbility : public UWheelInputAbility
{
	GENERATED_BODY()

protected:
	virtual void OpenWheel() override;
	virtual void ConfirmWheel(UCommonActivatableWidget* Wheel) override;
	virtual void HandleTap() override;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel")
	TSubclassOf<URadialSelectionWidget> WheelWidgetClass;

	UPROPERTY(EditDefaultsOnly, Category = "Wheel")
	FText RestoreOptionPrefix;

private:
	UYanTechniqueComponent* GetTechniqueComponent() const;
	void ActivateTechnique(FGameplayAbilitySpecHandle Handle) const;

	FGameplayAbilitySpecHandle SelectedTechniqueHandle;
	TArray<FGameplayAbilitySpecHandle> OptionHandles;
	TArray<FGameplayTag> OptionRestoreTags;
};
