#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "UIExtensionSystem.h"
#include "YanGameplayAbility_WithWidget.generated.h"


class UUserWidget;

UCLASS(BlueprintType, Blueprintable)
class YANGAMEABILITY_API UYanGameplayAbility_WithWidget : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Ability HUD Widget")
	TArray<TSubclassOf<UUserWidget>> WidgetClasses;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Ability HUD Widget", meta = (Categories = "HUD.Slot"))
	TArray<FGameplayTag> WidgetExtensionPointTags;

protected:
	//~Begin UGameplayAbility Interface
	virtual void OnGiveAbility(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilitySpec& Spec) override;
	virtual void OnRemoveAbility(const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilitySpec& Spec) override;
	//~End UGameplayAbility Interface

private:
	TArray<FUIExtensionHandle> WidgetExtensionHandles;
};

