#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameplayTagContainer.h"
#include "PairedMovement/PairedMovementModes.h"
#include "PairedMovement/PairedMovementTypes.h"
#include "Tasks/TargetingFilterTask_BasicFilterTemplate.h"

#include "GameplayAbility_PairedActionBase.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UAbilitySystemComponent;
class UContextualAnimSceneActorComponent;
class UContextualAnimSceneAsset;
class UGameplayEffect;
class UMoverComponent;
class UPairedSceneActorComponent;
class UTargetingPreset;
class UYanHealthComponent;
struct FMoverAuxStateContext;
struct FMoverSyncState;
struct FTargetingRequestHandle;

/**
 * 通用双人交互选人过滤器：
 * 按距离、前方扇区角度、高度差、存活、视线及目标配对/CAS 互斥状态筛选候选对手 Pawn。
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Paired Movement Target Filter"))
class UPairedMovementTargetingFilter : public UTargetingFilterTask_BasicFilterTemplate
{
	GENERATED_BODY()

public:
	/** 常规水平选人距离上限（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting", meta = (ClampMin = "10", Units = "cm"))
	float RangeCm = 500.0f;

	/** 权威端为远端客户端提供的距离延迟宽限上限（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting", meta = (ClampMin = "10", Units = "cm"))
	float RemoteAuthorityRangeCm = 580.0f;

	/** 常规前方扇区半角上限（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting", meta = (ClampMin = "1", ClampMax = "180", Units = "degrees"))
	float MaxHalfAngleDegrees = 45.0f;

	/** 权威端为远端客户端提供的前方扇区半角延迟宽限（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting", meta = (ClampMin = "1", ClampMax = "180", Units = "degrees"))
	float RemoteAuthorityMaxHalfAngleDegrees = 55.0f;

	/** 允许参与方之间的最大高度差（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting", meta = (ClampMin = "10", Units = "cm"))
	float MaxVerticalDeltaCm = 220.0f;

	/** 是否仅筛选玩家控制的 Pawn；关闭时同时兼容测试关卡中的非玩家假人 Pawn。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting")
	bool bPlayersOnly = false;

	/** 是否校验无遮挡视线。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Targeting")
	bool bRequireLineOfSight = true;

	/** 判断候选目标是否应被排除（true 表示过滤掉，false 表示保留）。 */
	UE_API bool ShouldFilterCandidate(const APawn* Leader, const APawn* Candidate) const;

protected:
	//~Begin UTargetingFilterTask_BasicFilterTemplate Interface
	UE_API virtual bool ShouldFilterTarget(const FTargetingRequestHandle& TargetingHandle, const FTargetingDefaultResultData& TargetData) const override;
	//~End UTargetingFilterTask_BasicFilterTemplate Interface
};

/**
 * 通用双人交互（CAS + ChaosMover + GameplayCamera）技能抽象基类：
 * 统一封装本地预测与物理帧对齐选人、双人互斥校验、CAS 偏移与有效时长自动推导、
 * 同步物理帧启停 ChaosMover、UPairedSceneActorComponent 动画与特写镜头生命周期管理、
 * 参与方死亡/离场/超时看门狗幂等收尾，以及自然完结时的可选目标 GameplayEffect / GameplayCue 扩展钩子。
 */
UCLASS(MinimalAPI, Abstract, Blueprintable)
class UGameplayAbility_PairedActionBase : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_PairedActionBase(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

	FName GetLeaderGroundModeName() const { return LeaderGroundModeName; }
	FName GetLeaderAirModeName() const { return LeaderAirModeName; }
	FName GetFollowerModeName() const { return FollowerModeName; }
	FName GetExitModeName() const { return ExitModeName; }
	bool ShouldLoopSceneAnimation() const { return bLoopSceneAnimation; }
	bool ShouldEndOnInputRelease() const { return bEndOnInputRelease; }
	const FPairedCameraShotConfig& GetActiveCameraShot() const { return ActiveCameraShot; }

	/** 解析 Pawn 水平前向（优先本地 ControlRotation 或 Mover 同步上来的 ControlRotation）。 */
	static UE_API FVector GetPawnHorizontalForward(const APawn& Pawn);

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	//~End UGameplayAbility Interface

	/** 返回主导方贴墙模式名称；不支持贴墙的技能返回 NAME_None。 */
	virtual FName ResolveLeaderWallModeName() const { return NAME_None; }

	/** 返回主导方（A）在会话期间是否原地锁位不动（清零起播速度且禁止跟随前向外推）。 */
	virtual bool ShouldStartWithStationaryLeader() const { return false; }

	/** 由子类构造本次会话的纯值运动与退出击飞参数。 */
	UE_API virtual bool BuildSessionMotionParams(APawn& Leader, APawn& Follower, FPairedMovementMotionParams& OutParams) const;

	/** 由子类填充本次会话的 CAS 资产映射与分阶段特写镜头配置。 */
	UE_API virtual void BuildSceneSessionConfig(APawn& Leader, APawn& Follower, const FPairedMovementMotionParams& EffectiveParams, FPairedSceneSessionConfig& OutConfig) const;

	/** 返回需追加到看门狗计时器的额外演出时长（秒，例如贴墙终结延长窗口）。 */
	virtual float ComputeWatchdogExtraSessionDuration(const FPairedMovementMotionParams& EffectiveParams) const { return 0.0f; }

	/** 会话启动完成后通知子类初始化专属运行态。 */
	virtual void OnPairedSessionStarted(APawn& Leader, APawn& Follower, const FPairedMovementMotionParams& EffectiveParams) {}

	/** 权威端收到输入松开时的可覆写处理；默认在会话活跃时执行双端同步优雅退出。 */
	UE_API virtual void OnPairedInputReleased(float TimeHeld);

	/** 权威端主导方 Mover 处于本会话活跃帧时的每帧扩展钩子（例如监听贴墙与阶段切换热切 CAS）。 */
	virtual void OnPairedLeaderMoverActiveFrame(const FMoverSyncState& SyncState, const FPairedMovementSyncState& PairedState) {}

	/** 会话收尾通知钩子；默认在自然完结时对跟随方应用可选 OnFinishTargetGameplayEffect 与 OnFinishGameplayCueTag。 */
	UE_API virtual void OnPairedSessionStopping(APawn* Leader, APawn* Follower, bool bCompletedNaturally, const TCHAR* Reason);

	/** 向双端调度同步物理帧结束控制效果并启动兜底超时，保持 CAS 与物理退出同帧收尾。 */
	UE_API void RequestGracefulSessionStop(const TCHAR* Reason);

	/** 由子类在自定义延迟退出（如进入终结阶段）后登记等待状态与兜底超时。 */
	UE_API void MarkCustomGracefulStopPending(int32 ExpectedEndServerFrame, const TCHAR* Reason, float FallbackTimeoutSeconds, bool bInEndEffectAlreadySubmitted = false);

	/** 查询当前会话运行状态与活跃参与方（供子类钩子使用）。 */
	bool IsSessionRunning() const { return bSessionRunning; }
	bool IsGracefulStopPending() const { return bGracefulStopPending; }
	uint64 GetActiveSessionId() const { return ActiveSessionId; }
	APawn* GetActiveLeaderPawn() const { return ActiveLeaderPawn.Get(); }
	APawn* GetActiveFollowerPawn() const { return ActiveFollowerPawn.Get(); }
	UMoverComponent* GetActiveLeaderMover() const { return ActiveLeaderMover.Get(); }
	UMoverComponent* GetActiveFollowerMover() const { return ActiveFollowerMover.Get(); }
	UPairedSceneActorComponent* GetActiveLeaderSceneComp() const { return ActiveLeaderSceneComp.Get(); }

	/** 双人同步播放的基础 CAS 资产（Primary = 玩家 A，Secondary = 玩家 B）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	TObjectPtr<UContextualAnimSceneAsset> SceneAsset;

	/** 选取玩家 B 的 TargetingPreset 资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	TObjectPtr<UTargetingPreset> TargetingPreset;

	/** 主导方（A）接地时使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName LeaderGroundModeName = UChaosPairedMoveGroundMode::ModeName;

	/** 主导方（A）悬空时使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName LeaderAirModeName = UChaosPairedMoveAirMode::ModeName;

	/** 跟随方（B）使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName FollowerModeName = UChaosPairedFollowMode::ModeName;

	/** 结束时切换到的常规 MovementMode 名称；留空则按着地状态与飞出状态自动选 Walking / Falling。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName ExitModeName = NAME_None;

	/** 常规阶段是否循环播放 CAS 动画；关闭时按单次播放结束。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bLoopSceneAnimation = true;

	/** 非循环单次 CAS 播完前是否关闭 AutoBlendOut 并保持尾帧直至同步物理帧退场。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bHoldEndPoseUntilMoverExit = false;

	/** 主导方（A）松开技能键时是否提前触发结束流程。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bEndOnInputRelease = true;

	/** 是否自动从 SceneAsset 首帧变换推导跟随方相对主导方的偏移与朝向偏角。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bUseSceneAuthoredRelativeOffset = true;

	/** 是否自动以 SceneAsset 有效播放时长作为本次会话时长（用于单次播完即结束/击飞的技能）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bUseSceneDuration = false;

	/** 常规阶段（Phase = Active）生效的导演特写镜头配置；ShotTag 留空时不切特写。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Camera")
	FPairedCameraShotConfig ActiveCameraShot;

	/** 会话自然播完时可选施加给跟随方（B）的 GameplayEffect（例如伤害、赫无重力或硬直效果）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Effects")
	TSubclassOf<UGameplayEffect> OnFinishTargetGameplayEffect;

	/** 会话自然播完时可选触发的 GameplayCue 标签（例如爆发特效/音效）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Effects", meta = (Categories = "GameplayCue"))
	FGameplayTag OnFinishGameplayCueTag;

private:
	UFUNCTION()
	void OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	UFUNCTION()
	void OnInputReleased(float TimeHeld);

	UFUNCTION()
	void OnLeaderLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent);

	UFUNCTION()
	void OnParticipantEndPlay(AActor* Actor, EEndPlayReason::Type Reason);

	UFUNCTION()
	void OnParticipantDeathStarted(AActor* OwningActor);

	UFUNCTION()
	void OnActiveLeaderMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	void OnActivationTargetDataSet(const FGameplayAbilityTargetDataHandle& TargetDataHandle, FGameplayTag ApplicationTag, uint32 RequestSerial);
	void OnTargetingSyncTimeout(uint32 RequestSerial);
	void CancelPendingTargetingSync();
	void ExecutePairedTargeting(uint32 RequestSerial);
	void OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);
	bool TryStartPairedSession(APawn& Leader, APawn& Follower);
	void OnGracefulStopFallbackTimeout();
	void OnMaxDurationExpired();
	void StopActivePairedSession(const TCHAR* Reason, bool bCompletedNaturally = false);
	void UnbindActiveSessionListeners();

	TWeakObjectPtr<UAbilitySystemComponent> PendingTargetDataASC;
	TWeakObjectPtr<UMoverComponent> PendingFrameWaitMover;
	FDelegateHandle PendingTargetDataDelegateHandle;
	FGameplayAbilitySpecHandle PendingTargetDataSpecHandle;
	FPredictionKey PendingTargetDataPredictionKey;

	TWeakObjectPtr<APawn> ActiveLeaderPawn;
	TWeakObjectPtr<APawn> ActiveFollowerPawn;
	TWeakObjectPtr<UMoverComponent> ActiveLeaderMover;
	TWeakObjectPtr<UMoverComponent> ActiveFollowerMover;
	TWeakObjectPtr<UPairedSceneActorComponent> ActiveLeaderSceneComp;
	TWeakObjectPtr<UPairedSceneActorComponent> ActiveFollowerSceneComp;
	TWeakObjectPtr<UYanHealthComponent> BoundLeaderHealth;
	TWeakObjectPtr<UYanHealthComponent> BoundFollowerHealth;

	FTimerHandle TargetDataWaitTimer;
	FTimerHandle FrameWaitTimer;
	FTimerHandle MaxDurationTimer;
	FTimerHandle GracefulStopFallbackTimer;

	FString PendingStopReason;
	uint64 ActiveSessionId = 0;
	int32 PendingTargetServerFrame = INDEX_NONE;
	int32 PendingStopServerFrame = INDEX_NONE;
	uint32 PendingTargetingRequestSerial = 0;
	uint32 TargetingRequestSerial = 0;
	bool bInputReleasedEarly = false;
	bool bSessionRunning = false;
	bool bObservedLeaderMoverActive = false;
	bool bGracefulStopPending = false;
	bool bEndEffectSubmitted = false;
};

#undef UE_API
