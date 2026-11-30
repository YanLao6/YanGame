#pragma once

#include "AttributeSet.h"
#include "TimerManager.h"
#include "YanUserWidget.h"
#include "CombatStatusWidgets.generated.h"


class UHorizontalBox;
class UProgressBar;
class UTextBlock;

/** 显示本地玩家当前生命值和滞后伤害条。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UHealthBarWidget : public UYanUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativePreConstruct() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UProgressBar> DamageLagBar;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UProgressBar> HealthBar;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> HealthText;

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar")
	FGameplayAttribute HealthAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar")
	FGameplayAttribute MaxHealthAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar")
	FLinearColor HealthColor = FLinearColor(0.9f, 0.1f, 0.1f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar")
	FLinearColor DamageLagColor = FLinearColor(1.0f, 0.82f, 0.1f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar", meta = (ClampMin = "0.0"))
	float DamageLagHold = 0.1f;

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar", meta = (ClampMin = "0.0"))
	float DamageLagDrainSpeed = 0.5f;

	UPROPERTY(EditDefaultsOnly, Category = "HealthBar", meta = (ClampMin = "0.01"))
	float UpdateInterval = 0.03f;

private:
	UFUNCTION()
	void UpdateHealthBar();

	void RefreshBars() const;

	FTimerHandle UpdateTimer;
	float CurrentFraction = 1.0f;
	float LaggedFraction = 1.0f;
	float HoldRemaining = 0.0f;
	bool bHasHealthSample = false;
};

/** 显示当前负荷和逐格机动能量。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UImpulseBarWidget : public UYanUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativePreConstruct() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UProgressBar> LoadBar;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> LoadText;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UHorizontalBox> ChargeBox;

	UPROPERTY(EditDefaultsOnly, Category = "Impulse")
	FGameplayAttribute LoadAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Impulse")
	FGameplayAttribute MaxLoadAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Impulse")
	FGameplayAttribute ChargeAttribute;

	UPROPERTY(EditDefaultsOnly, Category = "Impulse|Load")
	FLinearColor LoadLowColor = FLinearColor(0.10f, 0.85f, 0.20f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Impulse|Load")
	FLinearColor LoadMidColor = FLinearColor(0.95f, 0.85f, 0.10f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Impulse|Load")
	FLinearColor LoadHighColor = FLinearColor(0.90f, 0.10f, 0.10f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Impulse|Charge")
	FVector2D ChargeSlotSize = FVector2D(48.0f, 12.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Impulse|Charge", meta = (ClampMin = "0.0"))
	float ChargeSlotSpacing = 4.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Impulse|Charge")
	FLinearColor ChargeColor = FLinearColor(0.20f, 0.70f, 1.00f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Impulse", meta = (ClampMin = "0.01"))
	float UpdateInterval = 0.03f;

private:
	UFUNCTION()
	void RefreshImpulse();

	void RefreshLoad(const UAbilitySystemComponent& AbilitySystem);
	void RefreshCharge(const UAbilitySystemComponent& AbilitySystem);
	void RebuildChargeBars(int32 Count);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProgressBar>> ChargeBars;

	FTimerHandle UpdateTimer;
};

