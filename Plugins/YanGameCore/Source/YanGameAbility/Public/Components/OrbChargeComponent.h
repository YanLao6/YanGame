#pragma once

#include "Components/ActorComponent.h"
#include "OrbChargeComponent.generated.h"

#define UE_API YANGAMEABILITY_API

class USceneComponent;
class USoundBase;

/** 服务器维护蓄力进度，各端同步球体缩放和档位音效。 */
UCLASS(ClassGroup = Gameplay, meta = (BlueprintSpawnableComponent))
class UE_API UOrbChargeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UOrbChargeComponent();

	/** 指定表现组件；可由保留旧资产配置的 Actor 传入缩放范围和档位音效。 */
	void InitializeVisual(USceneComponent* InVisual, FVector2D InScaleRange, const TArray<TObjectPtr<USoundBase>>& InTierSounds);

	/** 仅服务器：更新归一化进度和档位。 */
	void AuthSetCharge(float Alpha, int32 Tier);

	/** 当前归一化蓄力进度。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Charge")
	float GetChargeAlpha() const { return ChargeAlpha; }

	//~Begin UActorComponent Interface
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

private:
	UFUNCTION()
	void OnRep_ChargeAlpha();

	UFUNCTION()
	void OnRep_ChargeTier();

	UPROPERTY(ReplicatedUsing = OnRep_ChargeAlpha)
	float ChargeAlpha = 0.0f;

	UPROPERTY(ReplicatedUsing = OnRep_ChargeTier)
	uint8 ChargeTier = 0;

	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> Visual;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> TierSounds;

	FVector2D ScaleRange = FVector2D(1.0f, 1.0f);
};

#undef UE_API
