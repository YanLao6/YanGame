#pragma once

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"

#include "GameplayAbility_WallDragCarry.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;
class UContextualAnimSceneAsset;
class UMoverComponent;
class UMoverContextualAnimSceneActorComponent;
class UWorld;

/**
 * 按墙摩擦抓持飞行状态能力（蓝图资产 GA_WallDrag_Carry）。
 *
 * 负责在同步物理帧提交双人 Carry 移动控制效果与配对胶囊接触禁用，启动外源轨迹循环 CAS（CAS_WallDrag_DragStart），
 * 周期向守方刷新抓持锚点快照并检测守方眩晕结束后的 BreakFree 输入；
 * 状态退出路由由内联 Transitions[]（SurfaceHit / InputRelease / Timeout）驱动。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_WallDragCarry : public UAbilityStateBase
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_WallDragCarry(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 返回当前抓持飞行的有效方向向量。 */
	FVector GetCurrentCarryDirection() const { return CurrentCarryDirection; }

	/** 返回当前抓持飞行会话编号。 */
	uint64 GetActiveCarrySessionId() const { return ActiveCarrySessionId; }

	/** 返回跨阶段保持的配对胶囊禁用会话编号。 */
	uint64 GetPairContactSessionId() const { return ActivePairContactSessionId; }

	/** 返回当前 Carry 控制效果序号。 */
	uint32 GetCarryUpdateSequence() const { return CarryUpdateSequence; }

	/** 返回守方锚点相对攻方的前向偏移（cm）。 */
	float GetCarryVictimForwardOffset() const { return CarryVictimForwardOffset; }

	/** 抓持飞行阶段的速度、微重力、类下落空控与最大时长参数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry")
	FWallDragCarryParams CarryParams;

	/** 飞行期间守方锚点相对攻方的前向偏移（cm，与 CAS_WallDrag_DragStart 对齐）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "20", ForceUnits = "cm"))
	float CarryVictimForwardOffset = 76.0f;

	/** 飞行期间守方锚点相对攻方的横向偏移（cm；左负右正，-7 对齐 CAS_WallDrag_DragStart 的 MeshToScene X=7）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry", meta = (ForceUnits = "cm"))
	float CarryVictimLateralOffset = -7.0f;

	/** 飞行期间守方锚点相对攻方的竖直偏移（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry", meta = (ForceUnits = "cm"))
	float CarryVictimVerticalOffset = 0.0f;

	/** 飞行期间守方相对抓持前进方向的朝向偏角（度；180 表示面向攻方，与 CAS_WallDrag_DragStart 对齐）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry", meta = (ForceUnits = "degrees"))
	float CarryVictimYawOffsetFromDirection = 180.0f;

	/**
	 * 预测攻方经 SchedulingDelaySeconds 滑行后的位置，并仅在短距离守方偏移段上执行防穿模钳制，
	 * 避免将整段前瞻飞行轨迹误截断在地面或远处墙体而导致守方落到攻方身后。
	 */
	UE_API static void ComputePredictedCarryAnchor(
		const UWorld* World,
		const APawn& Attacker,
		const APawn& Victim,
		const FVector& StartAttackerLocation,
		const FVector& CarryDir,
		const FVector& EffectiveCarryVelocity,
		double SchedulingDelaySeconds,
		float ForwardOffset,
		float LateralOffset,
		float VerticalOffset,
		bool bIncludeDestructible,
		FVector& OutAnchorLocation,
		FVector& OutAnchorVelocity,
		FVector& OutForwardDir);

	/** 服务端向守方刷新攻方飞行锚点快照的时间间隔（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0.016", ClampMax = "0.2", ForceUnits = "s"))
	float CarryAnchorRefreshIntervalSeconds = 0.033f;

	/** 守方锚点墙体防穿模钳制时是否包含可破坏物体通道。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Carry")
	bool bIncludeDestructibleForAnchorClamp = true;

	/** 抓持飞行阶段播放的外源轨迹循环 CAS 资产（默认配置 CAS_WallDrag_DragStart）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> CarryLoopSceneAsset;

protected:
	//~Begin UAbilityStateBase Interface
	UE_API virtual void OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload) override;
	UE_API virtual void OnStateTick(UInteractionSessionComponent* Session, float DeltaTime) override;
	UE_API virtual void OnStateExit(UInteractionSessionComponent* Session, bool bWasCancelled, bool bIsTransitioningOut) override;
	UE_API virtual bool HandleTransitionRequested(const UAbilityStateTransition* Transition, FGameplayTag& InOutNextStateTag, FAbilityStateTransitionPayload& InOutPayload) override;
	//~End UAbilityStateBase Interface

private:
	void RefreshVictimCarryAnchor(const APawn& Attacker, const APawn& Victim, const FVector& CarryDir, const FVector& CarryVelocity);
	void StartCarryExternalTrajectoryCAS(APawn& Attacker, APawn& Victim);
	void StopCarryCAS(AActor* Attacker, AActor* Victim);

	TWeakObjectPtr<UMoverComponent> AttackerMover;
	TWeakObjectPtr<UMoverComponent> VictimMover;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveCarrySceneComp;

	uint64 ActiveCarrySessionId = 0;
	uint64 ActivePairContactSessionId = 0;
	uint32 CarryUpdateSequence = 0;
	double LastAnchorRefreshWorldTime = 0.0;
	FVector CurrentCarryDirection = FVector::ForwardVector;
	FGameplayTag PendingTransitionNextTag;
};

#undef UE_API
