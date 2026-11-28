#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "MoverSimulationTypes.h"

#include "ChaosCharacterClinchCheck.generated.h"

#define UE_API YANGAMEMOVER_API

/** 挂载到允许发起 Clinch 的模式，供服务端裁决读取移动参数。 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosCharacterClinchCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API UChaosCharacterClinchCheck(const FObjectInitializer& ObjectInitializer);

	/** 贴身期间所处的运动模式。取空中模式以避开地面摩擦对水平锁定的干扰，落地后由落地判定自行切走 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch")
	FName TransitionToMode = FName("Falling");

	/** 缓动段时长（毫秒），决定贴上去的快慢。须与被抓方下发的效果取同一值 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch", meta = (ClampMin = "1", UIMin = "30", UIMax = "300", ForceUnits = "ms"))
	float PullDurationMs = 80.f;

	/** 缓动段的时间重映射指数：小于 1 起步快、末端收得缓 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch", meta = (ClampMin = "0.01", UIMin = "0.3", UIMax = "2"))
	float EaseExponent = 0.5f;

	/** 下落段水平回正的速度上限（cm/s） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxHoldSpeed = 600.f;

	/** 贴身效果的存续上限（毫秒），到期强制解除以免异常状态下被永久锁住 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch", meta = (ClampMin = "100", ForceUnits = "ms"))
	float MaxDurationMs = 8000.f;

	/** 允许进入贴身抓取的最小水平初速（cm/s），匹配发起技能的冲刺门槛（略留浮点容差） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch|Security", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinImpactSpeed = 650.f;

	/** 允许落位点偏离当前位置的最大水平距离（cm），阻断凭空借落位点远距瞬移 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch|Security", meta = (ClampMin = "10", ForceUnits = "cm"))
	float MaxAnchorDistance = 520.f;

	/** 允许落位点偏离当前位置的最大高度差（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch|Security", meta = (ClampMin = "10", ForceUnits = "cm"))
	float MaxVerticalAnchorOffset = 220.f;

	/** 允许悬停等待对侧同步的最长延迟（毫秒），阻断伪造极大时间戳实现 8 秒空中悬停 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Clinch|Security", meta = (ClampMin = "0", ForceUnits = "ms"))
	float MaxFallDelayMs = 600.f;


	/** 复核服务端求得的落位点与发起速度。 */
	bool CanClinchTo(const FVector& Location, const FVector& Velocity, const FVector& Anchor) const;

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	//~End UBaseMovementModeTransition Interface
};

#undef UE_API
