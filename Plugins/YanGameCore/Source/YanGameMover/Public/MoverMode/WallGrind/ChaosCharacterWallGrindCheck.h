#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "MoverSimulationTypes.h"

#include "ChaosCharacterWallGrindCheck.generated.h"

#define UE_API YANGAMEMOVER_API

/** 保留既有 Mover 资产的贴墙推进调参；物理 Transition 不再发起推进。 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosCharacterWallGrindCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API UChaosCharacterWallGrindCheck(const FObjectInitializer& ObjectInitializer);

	/** 推进期间所处的运动模式。取空中模式以避开地面摩擦干扰折线跟踪，推进结束后由落地判定自行切走 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind")
	FName TransitionToMode = FName("Falling");

	/**
	 * 摩擦减速度（cm/s²），与沿墙初速共同决定推进距离与时长。
	 * 应与发起技能扫描折线时所用的值一致：技能据此决定折线扫多长，此处据此决定滑多远。
	 * 不一致只会让两者中较短的一方先到，推进随之提前结束，不会出错但手感与预期有出入。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind", meta = (ClampMin = "0"))
	float Deceleration = 900.f;

	/** 缓动段时长（毫秒），决定贴上折线的快慢 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind", meta = (ClampMin = "1", UIMin = "30", UIMax = "300", ForceUnits = "ms"))
	float PullDurationMs = 80.f;

	/** 缓动段的时间重映射指数：小于 1 起步快、末端收得缓 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind", meta = (ClampMin = "0.01", UIMin = "0.3", UIMax = "2"))
	float EaseExponent = 0.5f;

	/** 悬停段回正的速度上限（cm/s） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxHoldSpeed = 600.f;

	/** 推进效果的存续上限（毫秒），到期强制解除以免异常状态下被永久锁住 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind", meta = (ClampMin = "100", ForceUnits = "ms"))
	float MaxDurationMs = 8000.f;

	/** 允许发起贴墙推进的最小水平速度（cm/s） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 650.f;

	/** 沿墙初速的绝对硬上限（cm/s） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float MaxEntrySpeed = 3000.f;

	/** 允许上传初速相对本帧权威水平速度的比例宽限（合法投影速度不大于合速度，留容差吸收帧间偏差） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "1.0"))
	float EntrySpeedSlackRatio = 1.15f;

	/** 允许上传初速相对本帧权威水平速度的固定宽限（cm/s） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float EntrySpeedFlatSlack = 100.f;

	/** 折线首点相对角色当前位置的最大水平距离（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "50", ForceUnits = "cm"))
	float MaxStartOffset2D = 650.f;

	/** 折线首点相对角色当前位置的最大高度差（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "10", ForceUnits = "cm"))
	float MaxStartVerticalOffset = 220.f;

	/** 相邻折线点之间的最大步长（cm），防止伪造跨图大折线段 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "20", ForceUnits = "cm"))
	float MaxSegmentLength = 300.f;

	/** 折线各点相对首点的最大高度漂移（cm）：贴墙折线限定在水平面，阻断空中爬升飞行 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "1", ForceUnits = "cm"))
	float MaxPathHeightDrift = 25.f;

	/** 折线总弧长上限（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "100", ForceUnits = "cm"))
	float MaxTotalPathLength = 2800.f;

	/** 共同起滑时刻允许的最大悬停延迟（毫秒），阻断伪造极大时间戳空中滞空 8 秒 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "0", ForceUnits = "ms"))
	float MaxGrindDelayMs = 600.f;

	/** 物理线程复核折线旁存在实体墙面的球探测半径（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "0", ForceUnits = "cm"))
	float WallVerifyRadius = 350.f;

	/** 物理线程复核附近存在被推目标 Pawn 的球探测半径（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WallGrind|Security", meta = (ClampMin = "0", ForceUnits = "cm"))
	float PawnVerifyRadius = 550.f;

	/** 校验游戏线程扫描的折线，或自治代理预测所用的同类数据。 */
	UE_API bool CanStartWallGrind(const FVector& Location, const FVector& Velocity, const TArray<FVector>& Path, float EntrySpeed) const;

	//~Begin UBaseMovementModeTransition Interface
	/** 输入包请求推进且折线有效时切换到 TransitionToMode */
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;

	/** 以本帧位置为起点、输入包折线为轨迹入队推进效果 */
	UE_API virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;
	//~End UBaseMovementModeTransition Interface
};

#undef UE_API
