#pragma once

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "ContextualAnimTypes.h"
#include "Engine/TimerHandle.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "WallDrag/States/WallDragStateTypes.h"

#include "GameplayAbility_WallDragFling.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UAnimMontage;
class UContextualAnimSceneActorComponent;
class UContextualAnimSceneAsset;
class UGameplayEffect;
class UMoverComponent;
class UMoverContextualAnimSceneActorComponent;

/** 终结甩飞能力内部的演出节拍状态。 */
UENUM(BlueprintType)
enum class EWallDragFlingBeat : uint8
{
	None,
	AligningWindup,
	WindupCloseup,
	ReleaseCloseup,
	Completed
};

/**
 * 按墙摩擦终结甩飞状态能力（蓝图资产 GA_WallDrag_Fling）。
 *
 * 包含两个连续节拍：
 * 1. 贴墙终结蓄力节拍（仅贴墙摩擦结束且空间未受阻时执行）：ContextualScene 锁位防掉落 + 左右镜像 0.5s CAS_WallDrag_DragEnd + 攻守同步特写镜头 1；
 * 2. 脱手甩出瞬间节拍：CAS 播完瞬间立刻解除守方控制并执行真实物理击飞，紧接切入特写镜头 2 与预留左右镜像脱手收势 Montage 槽位（当前留空），结束后 FinishSession。
 * 空飞松键/超时/天花板/地面/墙角受阻路径跳过特写与 CAS，直接执行纯物理直甩并 FinishSession。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_WallDragFling : public UAbilityStateBase
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_WallDragFling(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 按左右墙方位解析贴墙终结蓄力 CAS 资产，任一侧留空时回退另一侧。 */
	UE_API UContextualAnimSceneAsset* ResolveFlingSceneAsset(EWallDragWallSide WallSide) const;

	/** 按左右墙方位解析脱手收势 Montage 资产，任一侧留空时回退另一侧（双侧均空返回 nullptr）。 */
	UE_API UAnimMontage* ResolveReleaseAnimMontage(EWallDragWallSide WallSide) const;

	/** 判断给定切换来源是否应进入贴墙终结蓄力节拍（特写镜头 1 + 镜像 DragEnd CAS）。 */
	UE_API bool ShouldUseWallWindupBeat(bool bFromSurfaceDrag, ESurfaceDragType SurfaceType) const;

	/** 返回当前所处的终结演出节拍。 */
	UFUNCTION(BlueprintPure, Category = "Yan|WallDrag|Fling")
	EWallDragFlingBeat GetFlingBeat() const { return CurrentBeat; }

	/** 返回本次甩飞计算的最终世界空间物理击飞速度。 */
	UFUNCTION(BlueprintPure, Category = "Yan|WallDrag|Fling")
	FVector GetResolvedFlingVelocity() const { return PendingFlingVelocity; }

	/** 进入贴墙终结蓄力特写节拍（供对齐成功回调与无网格测试路径复用）。 */
	UE_API void EnterWindupCloseupBeat(bool bScheduleSafetyTimeout = true);

	/** 完成贴墙蓄力节拍：立即执行物理击飞释放并切入脱手释放特写节拍。 */
	UE_API void CompleteWindupAndExecuteRelease();

	/** 完成脱手释放特写节拍：回收特写镜头 2 并结束本次交互会话。 */
	UE_API void CompleteReleaseCloseupBeat();

	/** 左墙贴墙终结蓄力 CAS 资产（0.5s RootMotion 版 CAS_WallDrag_DragEnd_Left）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Windup")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallFlingSceneAsset;

	/** 右墙贴墙终结蓄力 CAS 资产（0.5s 镜像 RootMotion 版 CAS_WallDrag_DragEnd_Right）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Windup")
	TObjectPtr<UContextualAnimSceneAsset> RightWallFlingSceneAsset;

	/** 贴墙终结蓄力特写镜头 1 标签（与 CAS_WallDrag_DragEnd 同步开启，播完即切换或回收）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Windup", meta = (Categories = "Camera.Shot"))
	FGameplayTag FlingWindupCameraShotTag;

	/** 特写镜头 1 的运镜优先级覆写（<0 使用目录默认优先级）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Windup")
	int32 FlingWindupCameraShotPriority = 110;

	/** 特写镜头 1 是否攻守双方同步推入。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Windup")
	bool bApplyWindupCloseupToVictim = true;

	/** 贴墙终结 CAS 离场监听的安全超时兜底时长（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Windup", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float FlingWindupSafetyTimeoutSeconds = 0.85f;

	/** 左墙脱手瞬间攻方收势动画槽位（未制作时留空，运行时安全跳过）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Release")
	TObjectPtr<UAnimMontage> LeftWallReleaseAnimMontage;

	/** 右墙脱手瞬间攻方收势动画槽位（未制作时留空，运行时安全跳过）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Release")
	TObjectPtr<UAnimMontage> RightWallReleaseAnimMontage;

	/** 对方刚被抛出第一瞬间的特写镜头 2 标签（留空时仅在物理击飞瞬间回收特写 1）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Release", meta = (Categories = "Camera.Shot"))
	FGameplayTag FlingReleaseCameraShotTag;

	/** 特写镜头 2 的运镜优先级覆写（<0 使用目录默认优先级）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Release")
	int32 FlingReleaseCameraShotPriority = 115;

	/** 特写镜头 2 的持续时长（秒；<=0 且无收势动画时物理击飞同帧立即收尾）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Release", meta = (ClampMin = "0", ForceUnits = "s"))
	float FlingReleaseCloseupDurationSeconds = 0.25f;

	/** 特写镜头 2 是否同步作用于被抛出的守方（关闭则仅攻方保持脱手特写）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling|Release")
	bool bApplyReleaseCloseupToVictim = true;

	/** 墙角空间受阻时沿表面外法线尝试外推寻找安全位姿的单步距离（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "5", ForceUnits = "cm"))
	float FlingWallClearanceNudgeStep = 35.0f;

	/** 墙角空间受阻时允许外推寻位的最大次数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0", ClampMax = "8"))
	int32 FlingWallClearanceMaxAttempts = 3;

	/** 甩飞速度与安全方向合成参数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling")
	FWallDragFlingMathConfig FlingMathConfig;

	/** 甩飞释放瞬间攻方保留的最大水平惯性速率（cm/s，竖直速度归零防升空）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float AttackerFlingFollowThroughSpeed = 240.0f;

	/** 甩飞释放后延迟恢复攻守双方胶囊碰撞的分离保护时长（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0", ClampMax = "1.0", ForceUnits = "s"))
	float FlingPairContactClearDelaySeconds = 0.25f;

	/** 甩飞释放时施加禁止落地的持续时长（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "s"))
	float NoLandingDurationSeconds = 0.20f;

	/** 甩飞释放点的真实物理击飞效果（须为 UMoverLaunchGameplayEffect 或其蓝图子类）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> FlingLaunchEffect;

	/** 经历撞面摩擦后的强化甩飞终结伤害效果。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> FlingDamageWallEffect;

	/** 未撞面超时或天花板直甩时的基础终结伤害效果。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> FlingDamageAirEffect;

	/** 甩飞结束后施加给守方的短时防连抓保护效果。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> ImmunityEffect;

	/** 甩飞释放瞬间触发的 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag FlingCueTag;

	/** 甩飞释放重击震屏目录标签（Camera.Shake.*）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (Categories = "Camera.Shake"))
	FGameplayTag FlingCameraShakeTag;

	/** 甩飞释放震屏强度缩放。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (ClampMin = "0"))
	float FlingCameraShakeScale = 1.0f;

protected:
	//~Begin UAbilityStateBase Interface
	UE_API virtual void OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload) override;
	UE_API virtual void OnStateExit(UInteractionSessionComponent* Session, bool bWasCancelled, bool bIsTransitioningOut) override;
	//~End UAbilityStateBase Interface

private:
	bool TryStartFlingWindupCAS(UContextualAnimSceneAsset* FlingSceneAsset, const FVector& SurfaceNormal);
	void PollFlingAlignment();
	void CancelPendingFlingAlignment();
	void ExecuteFlingRelease(bool bEnterReleaseCloseup);
	void StopActiveFlingCAS();
	void StopActiveReleaseMontage();

	UFUNCTION()
	void OnFlingCASLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent);

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (AllowPrivateAccess = "true"))
	EWallDragFlingBeat CurrentBeat = EWallDragFlingBeat::None;

	UPROPERTY(Transient)
	FContextualAnimSceneBindings PendingFlingBindings;

	TWeakObjectPtr<UMoverComponent> AttackerMover;
	TWeakObjectPtr<UMoverComponent> VictimMover;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveFlingSceneComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> PendingFlingPrimaryComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> PendingFlingSecondaryComp;
	TWeakObjectPtr<UAnimMontage> ActiveReleaseMontage;

	FTimerHandle FlingAlignmentTimer;
	FTimerHandle FlingWindupSafetyTimer;
	FTimerHandle FlingReleaseCloseupTimer;
	double FlingAlignmentDeadline = 0.0;

	uint64 ActivePairContactSessionId = 0;
	EWallDragWallSide ActiveWallSide = EWallDragWallSide::LeftWall;
	ESurfaceDragType ActiveSurfaceType = ESurfaceDragType::Wall;
	FVector PendingFlingVelocity = FVector::ZeroVector;
	FVector PendingFlingOrigin = FVector::ZeroVector;
	FVector PendingFlingNormal = FVector::UpVector;
	FVector PendingFlingForward = FVector::ForwardVector;
	bool bFlingFromSurfaceDrag = false;
	bool bFlingReleased = false;
	bool bScheduledDeferredContactClear = false;
};

#undef UE_API
