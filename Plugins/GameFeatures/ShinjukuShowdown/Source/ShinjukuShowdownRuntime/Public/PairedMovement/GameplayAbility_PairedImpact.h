#pragma once

#include "CoreMinimal.h"
#include "PairedMovement/GameplayAbility_PairedActionBase.h"

#include "GameplayAbility_PairedImpact.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/**
 * 通用原地锁位双人 CAS + 导演特写 + 播完定点击飞技能（适用于五条悟夹击贴脸赫等抓取终结类技能）：
 * 1. CAS 播放期间主导方（A）通过 PairedHold 原地无重力悬停锁位（空中也不掉落），跟随方（B）通过 PairedFollow 对齐 CAS 相对位姿；
 * 2. CAS 起播瞬间双方同步切入 ActiveCameraShot 导演特写镜头，播完同步恢复各自原 1P/3P 视角；
 * 3. CAS 播完的确定性同步物理帧上，主导方保持原地不动（LeaderExitVelocityScale = 0），跟随方沿主导方水平前向精准击飞进入 Falling。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_PairedImpact : public UGameplayAbility_PairedActionBase
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_PairedImpact(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	//~Begin UGameplayAbility_PairedActionBase Interface
	virtual bool ShouldStartWithStationaryLeader() const override { return true; }
	UE_API virtual bool BuildSessionMotionParams(APawn& Leader, APawn& Follower, FPairedMovementMotionParams& OutParams) const override;
	//~End UGameplayAbility_PairedActionBase Interface

	/** CAS 播完后沿主导方（A）水平前向赋予跟随方（B）的击飞速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Knockback", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float KnockbackSpeed = 2400.0f;

	/** CAS 播完后附加给跟随方（B）的向上抬升速度（cm/s），确保平地击飞立即脱离地面进入 Falling。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Knockback", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float KnockbackUpwardBoost = 380.0f;

	/** 跟随方（B）击飞总速度上限（cm/s，0 表示不设上限）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Knockback", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxKnockbackSpeed = 3500.0f;

	/** 当 bUseSceneDuration 关闭或 CAS 未解析出有效时长时的兜底演出时长（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float FallbackDurationSeconds = 1.0f;

	/** 主导方（A）原地转向对齐目标前向的最大角速度（度/秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float LeaderTurnRateDegPerSec = 1440.0f;

	/** 主导方（A）转向平滑插值速率（0 表示线性满速直转）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ClampMin = "0", ClampMax = "60"))
	float LeaderTurnInterpSpeed = 16.0f;

	/** 未能从 CAS 首帧自动推导时的跟随方兜底相对偏移（cm，主导方局部空间）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ForceUnits = "cm"))
	FVector FallbackFollowerRelativeOffset = FVector(58.0, 0.0, 0.0);

	/** 未能从 CAS 首帧自动推导时的跟随方兜底相对朝向偏角（度；180 表示面向主导方）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ForceUnits = "degrees"))
	float FallbackFollowerRelativeYawDegrees = 180.0f;

	/** 跟随方（B）向 CAS 相对锚点收敛的最大追踪速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FollowerMaxTrackingSpeed = 4800.0f;

	/** 跟随方（B）对齐目标朝向的最大转向角速度（度/秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float FollowerTurnRateDegPerSec = 1440.0f;

	/** 跟随方（B）朝向平滑插值速率（0 表示线性满速直转）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedImpact|Alignment", meta = (ClampMin = "0", ClampMax = "60"))
	float FollowerTurnInterpSpeed = 16.0f;
};

#undef UE_API
