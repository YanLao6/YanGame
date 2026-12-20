#pragma once

#include "Abilities/StateMachine/AbilityStateTransition.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "WallDrag/States/WallDragStateTypes.h"

#include "WallDragTransitions.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UWallGrindAuthorityComponent;
struct FHitResult;

/**
 * 抓持飞行阶段前探表面转换器：
 * 每帧对攻守前方进行球体扫掠，命中实体表面后采样 3D 表面折线、计算左右墙方位 EWallDragWallSide，
 * 按表面分类与 GroundImpactBehavior 裁决流转至 WallDrag / GroundDrag / Fling。
 */
UCLASS(MinimalAPI, EditInlineNew, DefaultToInstanced, meta = (DisplayName = "WallDrag Surface Hit Transition"))
class UWallDragTransition_SurfaceHit : public UAbilityStateTransition
{
	GENERATED_BODY()

public:
	UE_API UWallDragTransition_SurfaceHit();

	/** 撞墙且存在有效折线时流转的目标状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag WallDragStateTag;

	/** 撞地且允许贴地拖行时流转的目标状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag GroundDragStateTag;

	/** 撞天花板、无有效折线或禁用贴地拖行时直转甩飞的目标状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag FlingStateTag;

	/** 撞击地面/斜坡时的默认行为策略。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surface")
	EGroundImpactBehavior GroundImpactBehavior = EGroundImpactBehavior::GroundDrag;

	/** 地面摩擦循环资产或回退是否可用（关闭时撞地将直接转入 Fling）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surface")
	bool bHasGroundSceneOrFallback = true;

	/** 3D 表面倾角分类与折线球体扫掠采样参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surface")
	FWallDragSurfaceTraceParams SurfaceTraceParams;

	/** 飞行期间前探撞面的扫掠前伸距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Carry", meta = (ClampMin = "30", ForceUnits = "cm"))
	float CarryProbeLookAheadDistance = 115.0f;

	/** 飞行前探撞面的球体扫掠半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Carry", meta = (ClampMin = "8", ForceUnits = "cm"))
	float CarryProbeSphereRadius = 28.0f;

	/** 撞面进入摩擦阶段时的保底沿面初速（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Drag", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float MinDragEntrySpeed = 950.0f;

	/** 采样折线所用的沿面减速度（cm/s²）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Drag", meta = (ClampMin = "0"))
	float DragDeceleration = 0.0f;

	//~Begin UAbilityStateTransition Interface
	UE_API virtual FAbilityStateTransitionResult Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, float DeltaTime) override;
	//~End UAbilityStateTransition Interface

private:
	bool ProbeCarrySurfaceHit(const UWorld& World, const APawn& Attacker, const APawn& Victim, const FVector& CarryDir, float CarryVictimForwardOffset, FHitResult& OutHit) const;
};

/**
 * 贴面摩擦结束转换器：
 * 订阅 UWallGrindAuthorityComponent::OnPairEnded，按结束原因分发：
 * 1. 挣脱 / 权威取消 / 参与方失效 -> AbortSession；
 * 2. 斜墙碰地且允许转贴地 -> 采样地面折线转 GroundDrag；
 * 3. 自然终点 / 减速归零 / 时长上限 / 攻方松键（ReleasedByAttacker） -> 透传末端位姿与 WallSide 转 Fling。
 */
UCLASS(MinimalAPI, EditInlineNew, DefaultToInstanced, meta = (DisplayName = "WallDrag Grind End Transition"))
class UWallDragTransition_GrindEnd : public UAbilityStateTransition
{
	GENERATED_BODY()

public:
	UE_API UWallDragTransition_GrindEnd();

	/** 斜墙底部碰地时流转的目标贴地摩擦状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag GroundDragStateTag;

	/** 摩擦自然结束或攻方松键后流转的目标甩飞状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag FlingStateTag;

	/** 是否允许斜墙底部碰地时自动尝试衔接地面 3D 摩擦。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	bool bAllowWallToGroundTransition = true;

	/** 斜墙转接地面时使用的 3D 表面折线采样参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surface")
	FWallDragSurfaceTraceParams GroundTransitionTraceParams;

	/** 斜墙转接地面时的保底沿面初速（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Drag", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float GroundTransitionMinEntrySpeed = 950.0f;

	/** 斜墙转接地面时的沿面减速度（cm/s²）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Drag", meta = (ClampMin = "0"))
	float GroundTransitionDeceleration = 0.0f;

	//~Begin UAbilityStateTransition Interface
	UE_API virtual void OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session) override;
	UE_API virtual void OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session) override;
	//~End UAbilityStateTransition Interface

private:
	void HandleWallGrindEnded(AActor* Target, EWallGrindEndReason Reason, const FWallGrindEndSnapshot& EndSnapshot);
	void UnbindWallGrind();

	TWeakObjectPtr<UWallGrindAuthorityComponent> BoundWallGrindComp;
	FDelegateHandle WallGrindEndedHandle;
};

#undef UE_API
