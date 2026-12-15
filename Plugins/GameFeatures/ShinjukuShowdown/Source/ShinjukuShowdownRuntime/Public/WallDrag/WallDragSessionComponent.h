#pragma once

#include "ActiveGameplayEffectHandle.h"
#include "Camera/GameplayCameraTypes.h"
#include "Components/ActorComponent.h"
#include "ContextualAnimTypes.h"
#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameplayTagContainer.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "WallDrag/WallDragConfigDataAsset.h"

#include "WallDragSessionComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UAbilitySystemComponent;
class UCameraStateComponent;
class UContextualAnimSceneActorComponent;
class UContextualAnimSceneAsset;
class UMoverComponent;
class UMoverContextualAnimSceneActorComponent;
class UYanHealthComponent;

/** 按墙摩擦玩法服务端会话状态机。 */
UENUM(BlueprintType)
enum class EWallDragPhase : uint8
{
	Idle,
	Carrying,
	Dragging,
	Flinging,
	Aborted
};

/** 抓持飞行命中表面后的策略裁决结果。 */
UENUM(BlueprintType)
enum class EWallDragCarryImpactDecision : uint8
{
	EnterWallDrag,
	EnterGroundDrag,
	EnterDirectFling
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnWallDragSessionFinished, bool /*bWasAborted*/);

/**
 * 按墙摩擦（WallDrag）服务端权威状态机与业务编排组件。
 *
 * 挂载在攻方 Pawn 上（按需创建），统一编排：
 *  1. Carrying：攻守同帧切入抓持飞行、禁用配对胶囊接触、周期同步守方锚点并持续 3D 前探表面；
 *  2. Dragging：命中墙面/斜墙/地面后采样 3D 表面折线、调度双人贴面推进与外源轨迹 CAS，
 *     并在每步距结算伤害、Load、UGeometryCollectionComponent 局部定向断裂与材质 Cue；
 *  3. Flinging / Aborted：合成表面外侧安全甩飞速度、处理墙角防穿透偏移或物理直甩降级、
 *     在释放点执行 ApplyNoLanding + ApplyLaunchEffectToTarget + 终结伤害 + 短时免疫保护；
 *     任何挣脱/打断/死亡/断线均经 Aborted 幂等清理全部状态。
 */
UCLASS(MinimalAPI, NotBlueprintable, Transient)
class UWallDragSessionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UWallDragSessionComponent();

	/** 在指定攻方 Actor 上查找或按需创建并注册会话组件。 */
	static UE_API UWallDragSessionComponent* FindOrCreate(AActor* Owner);

	/** 在指定 Actor 上查找已存在的会话组件，不创建。 */
	static UE_API UWallDragSessionComponent* Find(const AActor* Owner);

	/**
	 * 根据命中表面分类与配置裁决下一步流转：墙面摩擦、地面摩擦或直接甩飞。
	 * 纯函数，供运行时与单元测试共用。
	 */
	static UE_API EWallDragCarryImpactDecision EvaluateCarryImpactDecision(ESurfaceDragType SurfaceType, EGroundImpactBehavior GroundBehavior, bool bHasValidSurfacePath, bool bHasGroundSceneOrFallback);

	/**
	 * 由 CAS 第 0 帧相对位姿与表面分类推导 3D 表面标架 (T, N_perp, B) 下的攻守偏移与切线偏角。
	 * 墙面采用外法线分层站位，地面采用侧后水平编队避免叠罗汉。
	 */
	static UE_API void ComputeSurfaceFrameFormationOffsets(ESurfaceDragType  SurfaceType,
	                                                       const FTransform& AttackerRootInScene,
	                                                       const FTransform& VictimRootInScene,
	                                                       float             AttackerCapsuleRadius,
	                                                       float             VictimCapsuleRadius,
	                                                       float             WallNormalGap,
	                                                       float             GroundLateralOffset,
	                                                       float             GroundTrailingOffset,
	                                                       bool              bDeriveWallOffsetFromCAS,
	                                                       float             ConfigAttackerYawOffset,
	                                                       float             ConfigVictimYawOffset,
	                                                       FVector&          OutAttackerOffset,
	                                                       FVector&          OutVictimOffset,
	                                                       float&            OutAttackerYawOffset,
	                                                       float&            OutVictimYawOffset);

	/**
	 * 合成安全的世界空间甩飞速度向量：
	 * 撞面结束时严格保证具备正外法线分量，确保斜墙与地面均向表面外侧前方甩出。
	 */
	static UE_API FVector ComputeSafeFlingVelocity(bool                            bFromSurfaceDrag,
	                                               ESurfaceDragType                SurfaceType,
	                                               const FVector&                  ForwardOrTangent,
	                                               const FVector&                  SurfaceNormal,
	                                               const UWallDragConfigDataAsset* Config);

	/** 服务端启动一次完整的按墙摩擦会话。 */
	UE_API bool BeginSession(APawn* InTarget, const UWallDragConfigDataAsset* InConfig);

	/** 服务端立即异常中止当前会话并清理全部移动、CAS、GE 与镜头状态，不触发甩飞。 */
	UE_API void AbortSession(const TCHAR* Reason = TEXT("ExternalCancel"));

	/** 返回当前所处的会话阶段。 */
	EWallDragPhase GetPhase() const { return Phase; }

	/** 会话是否处于活跃进行中（非 Idle）。 */
	bool IsSessionActive() const { return Phase != EWallDragPhase::Idle; }

	/** 返回当前被抓目标 Pawn。 */
	APawn* GetActiveVictim() const { return ActiveVictim.Get(); }

	/** 会话自然完成（Fling 释放后）或异常中止（Aborted）时广播，每次会话保证至多触发一次。 */
	FOnWallDragSessionFinished OnSessionFinished;

	//~Begin UActorComponent Interface
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End UActorComponent Interface

private:
	void TickCarrying(float DeltaTime);
	void RefreshVictimCarryAnchor(const APawn& Attacker, const FVector& CarryDir, const FVector& CarryVelocity);
	bool ProbeCarrySurfaceHit(const APawn& Attacker, const APawn& Victim, const FVector& CarryDir, FHitResult& OutHit) const;

	bool TransitionToDragging(const FWallDragSurfaceTraceResult& TraceResult, const FHitResult& InitialHit);
	void TransitionToFling(bool bFromSurfaceDrag, ESurfaceDragType SurfaceType, const FVector& ForwardOrTangent, const FVector& SurfaceNormal);
	bool TryStartFlingCAS(UContextualAnimSceneAsset* FlingSceneAsset, const FVector& SurfaceNormal);
	void PollFlingAlignment();
	void CancelPendingFlingAlignment();
	void ScheduleFlingRelease(float DelaySeconds);
	void ExecuteFlingRelease();

	void StartExternalTrajectoryDragCAS(uint64 WallGrindSessionId, ESurfaceDragType SurfaceType);
	void StopActiveCAS();

	void HandleWallGrindStarted(uint64 WallGrindSessionId, AActor* Target, ESurfaceDragType SurfaceType);
	void HandleWallGrindDistanceStep(AActor* Target, const FWallGrindDistanceStepSnapshot& Step);
	void HandleWallGrindEnded(AActor* Target, EWallGrindEndReason Reason, const FWallGrindEndSnapshot& EndSnapshot);
	void HandleSurfaceStepFeedbackAndDestruction(const FWallGrindDistanceStepSnapshot& Step) const;

	void BindSafetyListeners(APawn& Attacker, APawn& Victim);
	void UnbindSafetyListeners();
	void BindWallGrindDelegates(UWallGrindAuthorityComponent& GrindComp);
	void UnbindWallGrindDelegates();

	void ApplySessionStartEffects(APawn& Attacker, APawn& Victim);
	void RemoveVictimControlEffects();
	void RemoveAllOwnedEffectsAndTags();
	void ApplyCameraPerspectiveOverrides(APawn& Attacker, APawn& Victim);
	void ClearCameraPerspectiveOverrides();
	void SendCarryEndEffects(bool bClearPairContact, int32 TargetServerFrame = INDEX_NONE);
	void ClearPairContacts(int32 TargetServerFrame = INDEX_NONE, float ExtraDelaySeconds = 0.0f);
	void CleanupSessionInternal(bool bWasAborted);

	void TriggerGameplayCue(const FGameplayTag& CueTag, const FVector& Location, const FVector& Normal) const;
	void PlayCameraShakeOnParticipants(const FGameplayTag& ShakeTag, float Scale) const;

	UFUNCTION()
	void OnParticipantEndPlay(AActor* Actor, EEndPlayReason::Type Reason);

	UFUNCTION()
	void OnParticipantDeathStarted(AActor* OwningActor);

	UFUNCTION()
	void OnFlingCASLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent);

	void OnAttackerInterruptTagChanged(FGameplayTag Tag, int32 NewCount);

	EWallDragPhase Phase                      = EWallDragPhase::Idle;
	uint64         ActiveCarrySessionId       = 0;
	uint64         ActivePairContactSessionId = 0;
	uint64         ActiveWallGrindSessionId   = 0;
	uint32         CarryUpdateSequence        = 0;

	TWeakObjectPtr<const UWallDragConfigDataAsset>          ActiveConfig;
	TWeakObjectPtr<APawn>                                   ActiveVictim;
	TWeakObjectPtr<UMoverComponent>                         AttackerMover;
	TWeakObjectPtr<UMoverComponent>                         VictimMover;
	TWeakObjectPtr<UAbilitySystemComponent>                 AttackerASC;
	TWeakObjectPtr<UAbilitySystemComponent>                 VictimASC;
	TWeakObjectPtr<UWallGrindAuthorityComponent>            BoundWallGrindComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveDragSceneComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveFlingSceneComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> PendingFlingPrimaryComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> PendingFlingSecondaryComp;

	TWeakObjectPtr<UYanHealthComponent>   BoundAttackerHealth;
	TWeakObjectPtr<UYanHealthComponent>   BoundVictimHealth;
	TWeakObjectPtr<UCameraStateComponent> AttackerCameraComp;
	TWeakObjectPtr<UCameraStateComponent> VictimCameraComp;
	FCameraShotHandle                     AttackerPerspectiveHandle;
	FCameraShotHandle                     VictimPerspectiveHandle;

	FDelegateHandle WallGrindStartedHandle;
	FDelegateHandle WallGrindStepHandle;
	FDelegateHandle WallGrindEndedHandle;
	FDelegateHandle AttackerGrabbedTagHandle;
	FDelegateHandle AttackerClinchTagHandle;

	TArray<FActiveGameplayEffectHandle, TInlineAllocator<4>> VictimControlEffectHandles;
	TArray<FActiveGameplayEffectHandle, TInlineAllocator<2>> AttackerOwnedEffectHandles;
	FActiveGameplayEffectHandle                              VictimStunEffectHandle;
	bool                                                     bOwnsLooseVictimGrabbedTag  = false;
	bool                                                     bOwnsLooseAttackerActiveTag = false;

	double           CarryStartWorldTime          = 0.0;
	double           LastAnchorRefreshWorldTime   = 0.0;
	FVector          CurrentCarryDirection        = FVector::ForwardVector;
	ESurfaceDragType ActiveSurfaceType            = ESurfaceDragType::Wall;
	bool             bHasTransitionedWallToGround = false;

	// Fling 阶段状态
	UPROPERTY(Transient)
	FContextualAnimSceneBindings PendingFlingBindings;
	FTimerHandle                 FlingAlignmentTimer;
	FTimerHandle                 FlingReleaseTimer;
	double                       FlingAlignmentDeadline         = 0.0;
	FVector                      PendingFlingVelocity           = FVector::ZeroVector;
	FVector                      PendingFlingOrigin             = FVector::ZeroVector;
	FVector                      PendingFlingNormal             = FVector::UpVector;
	FVector                      PendingFlingForward            = FVector::ForwardVector;
	bool                         bFlingFromSurfaceDrag          = false;
	bool                         bFlingReleased                 = false;
	bool                         bScheduledDeferredContactClear = false;
};

#undef UE_API
