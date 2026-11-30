#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "GameFramework/GameplayMessageSubsystem.h"
#include "QuickBarInputAbilities.generated.h"

class UQuickBarComponent;
struct FQuickBarActiveIndexChangedMessage;
struct FQuickBarSlotsChangedMessage;

/** 将一次快捷栏输入转发到拥有者的技能系统。 */
UCLASS(Abstract, Blueprintable)
class UQuickBarInputAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual FGameplayTag GetInputEventTag() const PURE_VIRTUAL(UQuickBarInputAbility::GetInputEventTag, return FGameplayTag(););
};

UCLASS(Blueprintable)
class UQuickBarCycleForwardAbility : public UQuickBarInputAbility
{
	GENERATED_BODY()

public:
	UQuickBarCycleForwardAbility();

protected:
	virtual FGameplayTag GetInputEventTag() const override { return CycleForwardEventTag; }

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (Categories = "Event.QuickBar"))
	FGameplayTag CycleForwardEventTag;
};

UCLASS(Blueprintable)
class UQuickBarCycleBackwardAbility : public UQuickBarInputAbility
{
	GENERATED_BODY()

public:
	UQuickBarCycleBackwardAbility();

protected:
	virtual FGameplayTag GetInputEventTag() const override { return CycleBackwardEventTag; }

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (Categories = "Event.QuickBar"))
	FGameplayTag CycleBackwardEventTag;
};

UCLASS(Blueprintable)
class UQuickBarSetSlotAbility : public UQuickBarInputAbility
{
	GENERATED_BODY()

public:
	UQuickBarSetSlotAbility();

protected:
	virtual FGameplayTag GetInputEventTag() const override { return SetSlotEventTag; }

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (Categories = "Event.QuickBar.SetSlot"))
	FGameplayTag SetSlotEventTag;
};

/** 持续监听快捷栏事件，并为装备移出处理槽位回退。 */
UCLASS(Blueprintable)
class UQuickBarInputHostAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UQuickBarInputHostAbility();

protected:
	virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	virtual void EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
		FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (Categories = "Event.QuickBar"))
	FGameplayTag SetSlotEventTag;

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (Categories = "Event.QuickBar"))
	FGameplayTag CycleForwardEventTag;

	UPROPERTY(EditDefaultsOnly, Category = "QuickBar", meta = (Categories = "Event.QuickBar"))
	FGameplayTag CycleBackwardEventTag;

private:
	UFUNCTION()
	void HandleSetSlot(FGameplayEventData Payload);

	UFUNCTION()
	void HandleCycleForward(FGameplayEventData Payload);

	UFUNCTION()
	void HandleCycleBackward(FGameplayEventData Payload);

	void HandleActiveIndexChanged(FGameplayTag Channel, const FQuickBarActiveIndexChangedMessage& Payload);
	void HandleSlotsChanged(FGameplayTag Channel, const FQuickBarSlotsChangedMessage& Payload);
	UQuickBarComponent* GetQuickBar() const;

	TArray<int32> ActiveSlotHistory;
	FGameplayMessageListenerHandle SlotsListener;
	FGameplayMessageListenerHandle ActiveIndexListener;
};
