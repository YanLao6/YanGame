#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "PairedMovement/PairedMovementModes.h"
#include "PairedMovement/PairedMovementTypes.h"
#include "Tasks/TargetingFilterTask_BasicFilterTemplate.h"

#include "GameplayAbility_PairedMovement.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UAbilitySystemComponent;
class UAbilityTask_WaitInputRelease;
class UContextualAnimSceneActorComponent;
class UContextualAnimSceneAsset;
class UMoverComponent;
class UPairedSceneActorComponent;
class UTargetingPreset;
class UYanHealthComponent;
struct FMoverAuxStateContext;
struct FMoverSyncState;
struct FTargetingRequestHandle;

/**
 * 通用双人协同移动选人过滤器：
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
 * 通用 CAS + ChaosMover 双人协同移动技能基类：
 * 客户端本地预测激活并上报物理帧号，服务端对齐物理帧后运行 TargetingPreset 选定玩家 B，
 * 在同步物理帧向 A、B 下发各自配置的 MovementMode 与运动参数，同时启动 CAS 同步动画；
 * 支持按配置循环播放 CAS、A 松键提前结束、最大时长结束以及参与方失效/死亡的幂等安全收尾。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_PairedMovement : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_PairedMovement(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

	/** 按当前贴墙侧方位解析应播放的 CAS 资产（左/右墙任一留空时回退另一侧，均留空时回退常规 SceneAsset）。 */
	UE_API UContextualAnimSceneAsset* ResolveSceneAssetForWallState(EPairedWallState WallState) const;

	/** 按当前贴墙侧方位与演出阶段解析应播放的 CAS 资产（终结阶段优先左/右墙终结资产）。 */
	UE_API UContextualAnimSceneAsset* ResolveSceneAssetForState(EPairedWallState WallState, EPairedMovementPhase Phase) const;

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	//~End UGameplayAbility Interface

	/** 双人同步播放的常规 CAS 资产（Primary = 玩家 A，Secondary = 玩家 B）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	TObjectPtr<UContextualAnimSceneAsset> SceneAsset;

	/** 左墙贴墙推进时切换播放的 CAS 资产（墙在 A 左侧，左手推 B 摁墙）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Wall")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallSceneAsset;

	/** 右墙贴墙推进时切换播放的 CAS 资产（墙在 A 右侧，右手推 B 摁墙）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Wall")
	TObjectPtr<UContextualAnimSceneAsset> RightWallSceneAsset;

	/** 左墙贴墙结束时切换播放的单次终结 CAS 资产（左墙镜像版，留空时回退右墙终结资产）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallFinishSceneAsset;

	/** 右墙贴墙结束时切换播放的单次终结 CAS 资产（留空时回退左墙终结资产）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> RightWallFinishSceneAsset;

	/** 是否自动从终结 CAS 蒙太奇有效时长推导 WallFinishDurationSeconds（关闭时沿用 MotionParams.WallParams 中手动配置的时长）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	bool bUseWallFinishSceneDuration = true;

	/** 贴墙终结 CAS 播放期间切入的导演特写镜头标签（播完自动恢复原视角）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish", meta = (Categories = "Camera.Shot"))
	FGameplayTag WallFinishCameraShotTag;

	/** 贴墙终结特写镜头的运镜优先级覆写（<0 使用目录默认优先级）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	int32 WallFinishCameraShotPriority = 110;

	/** 贴墙终结特写镜头是否同步作用于跟随方（B）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|WallFinish")
	bool bApplyWallFinishCameraToFollower = true;

	/** 选取玩家 B 的 TargetingPreset 资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	TObjectPtr<UTargetingPreset> TargetingPreset;

	/** 主导方（A）接地时使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName LeaderGroundModeName = UChaosPairedMoveGroundMode::ModeName;

	/** 主导方（A）悬空时使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName LeaderAirModeName = UChaosPairedMoveAirMode::ModeName;

	/** 主导方（A）推到墙面贴墙推进时使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName LeaderWallModeName = UChaosPairedMoveWallMode::ModeName;

	/** 跟随方（B）使用的 MovementMode 名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName FollowerModeName = UChaosPairedFollowMode::ModeName;

	/** 结束时切换到的常规 MovementMode 名称；留空则按着地状态自动选 Walking / Falling。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Modes")
	FName ExitModeName = NAME_None;

	/** 协同期间是否循环播放 CAS 动画；关闭时按单次播完离场结束。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bLoopSceneAnimation = true;

	/** 主导方（A）松开技能键时是否立即双端同步结束。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bEndOnInputRelease = true;

	/** 是否自动从 SceneAsset 首帧变换推导跟随方相对主导方的偏移与朝向偏角。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	bool bUseSceneAuthoredRelativeOffset = true;

	/** 主导方推进速度、0.2 控制权、最大时长及跟随方收敛参数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement|Motion")
	FPairedMovementMotionParams MotionParams;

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
	void TrySwitchActiveSceneForState(EPairedWallState NewWallState, EPairedMovementPhase NewPhase);
	void RequestGracefulSessionStop(const TCHAR* Reason);
	void RequestWallFinishStop(const TCHAR* Reason, float FinishDurationSeconds);
	void OnGracefulStopFallbackTimeout();
	void OnMaxDurationExpired();
	void StopActivePairedSession(const TCHAR* Reason);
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
	TWeakObjectPtr<UContextualAnimSceneAsset> ActiveSceneAsset;

	FTimerHandle TargetDataWaitTimer;
	FTimerHandle FrameWaitTimer;
	FTimerHandle MaxDurationTimer;
	FTimerHandle GracefulStopFallbackTimer;

	FString PendingStopReason;
	uint64 ActiveSessionId = 0;
	EPairedWallState ActiveCasWallState = EPairedWallState::None;
	EPairedMovementPhase ActiveCasPhase = EPairedMovementPhase::Active;
	int32 PendingTargetServerFrame = INDEX_NONE;
	int32 PendingStopServerFrame = INDEX_NONE;
	uint32 PendingTargetingRequestSerial = 0;
	uint32 TargetingRequestSerial = 0;
	bool bInputReleasedEarly = false;
	bool bSessionRunning = false;
	bool bObservedLeaderMoverActive = false;
	bool bGracefulStopPending = false;
	bool bEndEffectSubmitted = false;
	bool bWallFinishPending = false;
};

#undef UE_API
