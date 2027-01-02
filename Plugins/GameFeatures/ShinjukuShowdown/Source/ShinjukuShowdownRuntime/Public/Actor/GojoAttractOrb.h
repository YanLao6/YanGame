#pragma once

#include "Actor/GojoChargeOrb.h"
#include "Engine/NetSerialization.h"

#include "GojoAttractOrb.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UNiagaraSystem;
class USoundBase;

/**
 * 苍（蓝方吸引球）：蓄力期间挂在手上、松手后脱手进入操控阶段，两个阶段都会吸引周围的 Pawn（施法者除外）。
 *
 * 吸引半径随蓄力进度插值；进入 InnerRadius 后锁定，以受限速度飞向球心并跟随直到球销毁。
 * 操控阶段由父类从服务器 Pawn 视点和 Mover 输入中的 ControlRotation 推进目标点：
 * 左键推远、右键拉近，左 Ctrl 放弃操控并直接销毁球。
 */
UCLASS(MinimalAPI)
class AGojoAttractOrb : public AGojoChargeOrb
{
	GENERATED_BODY()

public:
	UE_API AGojoAttractOrb();

	/** 仅在服务器上调用：在 Location 播放爆炸并销毁自身，蓄力与操控阶段均可。 */
	UE_API void AuthDetonate(const FVector& Location);

protected:
	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

	//~Begin AMoverAttractionActor Interface
	UE_API virtual float GetAttractRadius_Implementation() const override;
	//~End AMoverAttractionActor Interface

	/** 蓄力进度 0 与 1 时的吸引半径（cm） */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoOrb")
	FVector2D AttractRadiusRange = FVector2D(100.0f, 500.0f);

	/** 被引爆时的特效 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoOrb|Detonate")
	TSoftObjectPtr<UNiagaraSystem> DetonateEffect;

	/** 被引爆时的音效 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoOrb|Detonate")
	TSoftObjectPtr<USoundBase> DetonateSound;

private:
	UFUNCTION(NetMulticast, Reliable)
	UE_API void MulticastDetonate(FVector_NetQuantize Location);

	// 非专用服务器：提前加载并持有，避免在爆炸那一帧同步加载卡顿
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraSystem> LoadedDetonateEffect;

	UPROPERTY(Transient)
	TObjectPtr<USoundBase> LoadedDetonateSound;
};

#undef UE_API
