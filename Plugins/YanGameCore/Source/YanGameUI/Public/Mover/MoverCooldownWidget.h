#pragma once

#include "GameplayTagContainer.h"
#include "TimerManager.h"
#include "YanUserWidget.h"
#include "MoverCooldownWidget.generated.h"


class UHorizontalBox;
class UProgressBar;
class USizeBox;
class UTextBlock;

/** 绑定一个 Mover 疲劳通道及其就绪名称。 */
USTRUCT(BlueprintType)
struct YANGAMEUI_API FMoverCooldownEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Cooldown", meta = (Categories = "Mover.Fatigue"))
	FGameplayTag FatigueTag;

	UPROPERTY(EditAnywhere, Category = "Cooldown")
	FText Label;
};

/** 显示预测的移动技能疲劳以及冷却结束后的淡出。 */
UCLASS(Blueprintable)
class YANGAMEUI_API UMoverCooldownWidget : public UYanUserWidget
{
	GENERATED_BODY()

public:
	UMoverCooldownWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UHorizontalBox> EntryBox;

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown")
	TArray<FMoverCooldownEntry> Entries;

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown")
	FText LandingHint;

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown|Style")
	FVector2D EntrySize = FVector2D(72.0f, 28.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown|Style", meta = (ClampMin = "0.0"))
	float EntrySpacing = 6.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown|Style")
	FLinearColor ReadyColor = FLinearColor(0.20f, 0.80f, 0.35f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown|Style")
	FLinearColor RecoveringColor = FLinearColor(0.95f, 0.65f, 0.10f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown|Style", meta = (ClampMin = "0.0"))
	float FadeOutDuration = 1.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Cooldown", meta = (ClampMin = "0.01"))
	float UpdateInterval = 0.05f;

private:
	UFUNCTION()
	void RefreshCooldowns();

	void BuildEntries();
	void RefreshSpacing();
	void ShowEntry(int32 Index, float Percent, const FLinearColor& FillColor, const FText& Text, float Opacity);

	UPROPERTY(Transient)
	TArray<TObjectPtr<USizeBox>> EntryRoots;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProgressBar>> EntryBars;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTextBlock>> EntryTexts;

	TArray<double> ReadyTimes;
	FTimerHandle UpdateTimer;
};

