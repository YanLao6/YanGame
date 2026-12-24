#pragma once

#include "Camera/GameplayCameraTypes.h"
#include "ContextualAnimSceneActorComponent.h"
#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "GameplayTagContainer.h"
#include "MoverSimulationTypes.h"
#include "PairedMovement/PairedMovementTypes.h"

#include "PairedSceneActorComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UAnimInstance;
class UCameraStateComponent;
class UContextualAnimSceneAsset;
class UMoverComponent;
class USkinnedMeshComponent;
struct FStreamableHandle;

/**
 * 通用双人交互 CAS + GameplayCamera 适配组件：
 * 1. 自动从双人 CAS 资产首帧 MeshToScene 与骨骼变换推导跟随方相对主导方的偏移与朝向偏角；
 * 2. 服务端启动/停止双人 CAS 并通过单一 FPairedSceneSessionConfig 复制会话演出配置，客户端在双方 ChaosMover 就绪后起播，
 *    并在状态变化时跟随本地确定性 ChaosMover 同步状态零延迟本地热切 CAS，同时预加载相关蒙太奇与压缩混出时间；
 * 3. 起播时禁用蒙太奇自身 RootMotion 消费（由 ChaosMover 统一驱动胶囊）、断开 MontageSync 防止时长差异触发提前离场、
 *    支持循环维持或单次播完尾帧保持，并按当前演出阶段（Active / WallFinish）对称驱动双方本地导演特写镜头与离场回收。
 */
UCLASS(MinimalAPI, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UPairedSceneActorComponent : public UContextualAnimSceneActorComponent
{
	GENERATED_BODY()

public:
	UE_API explicit UPairedSceneActorComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/**
	 * 从双人 CAS 资产首帧（Time = 0）的 Primary / Secondary 轨道变换及参与方 MeshToRoot 关系，
	 * 自动推导跟随方（B）在主导方（A）局部坐标系（X 前、Y 右、Z 上）下的相对偏移与朝向偏角（度）。
	 */
	static UE_API bool ComputeRelativeOffsetFromSceneAsset(
		const UContextualAnimSceneAsset& SceneAsset,
		const APawn& Leader,
		const APawn& Follower,
		FVector& OutLocalOffset,
		float& OutRelativeYawDegrees);

	/**
	 * 纯变换版本：给定 CAS 首帧中 Primary 与 Secondary 根组件在场景空间中的变换，计算相对偏移与相对偏角。
	 */
	static UE_API bool ComputeRelativeOffsetFromSceneTransforms(
		const FTransform& LeaderInScene,
		const FTransform& FollowerInScene,
		FVector& OutLocalOffset,
		float& OutRelativeYawDegrees);

	/** 按贴墙侧方位解析应播放的 CAS 资产（左/右墙任一为空时回退另一侧，均为空时回退常规 BaseAsset）。 */
	static UE_API UContextualAnimSceneAsset* ResolvePairedSceneAssetForWallState(
		EPairedWallState WallState,
		UContextualAnimSceneAsset* BaseAsset,
		UContextualAnimSceneAsset* LeftWallAsset,
		UContextualAnimSceneAsset* RightWallAsset);

	/** 按贴墙侧方位与演出阶段解析应播放的 CAS 资产（终结阶段优先左/右墙终结资产，缺失时回退另一侧或常规贴墙资产）。 */
	static UE_API UContextualAnimSceneAsset* ResolvePairedSceneAssetForState(
		EPairedWallState WallState,
		EPairedMovementPhase Phase,
		UContextualAnimSceneAsset* BaseAsset,
		UContextualAnimSceneAsset* LeftWallAsset,
		UContextualAnimSceneAsset* RightWallAsset,
		UContextualAnimSceneAsset* LeftWallFinishAsset,
		UContextualAnimSceneAsset* RightWallFinishAsset);

	/** 计算双人 CAS 资产各轨道蒙太奇的最大有效播放时长（PlayLength / RateScale，秒）；无效资产返回 0。 */
	static UE_API float ComputeSceneEffectiveDurationSeconds(const UContextualAnimSceneAsset* SceneAsset);

	/** 向主动画实例及其全部 LinkedAnimInstances 写入指定动画曲线覆写值，用于协同移动期间零帧延迟关闭腿部 IK。 */
	static UE_API void OverrideAnimCurveOnMesh(
		USkinnedMeshComponent* SkinnedMeshComponent,
		UAnimInstance* MainAnimInstance,
		FName CurveName,
		float Value);

	/** 协同交互 CAS 播放期间强制置 1 的腿部 IK 关闭曲线名（设为 None 则仅依赖蒙太奇自身曲线）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName DisableLegIKCurveName = TEXT("DisableLegIK");

	/** 协同移动期间角色 CAS 骨骼网格体 3D 视觉朝向（墙面俯仰/倾斜墙面滚转/地面斜坡俯仰）的平滑插值速率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement", meta = (ClampMin = "0.5", ClampMax = "60"))
	float VisualTiltInterpSpeed = 8.0f;

	/** 退出协同移动后骨骼网格体平滑回正至直立姿态的插值速率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement", meta = (ClampMin = "0.5", ClampMax = "60"))
	float VisualTiltRecoveryInterpSpeed = 10.0f;

	/** 平地斜坡推进时角色 CAS 骨骼网格体允许的最大视觉俯仰角（度）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ClampMax = "45", ForceUnits = "degrees"))
	float MaxGroundSlopeVisualPitchDegrees = 25.0f;

	/** 获取角色未叠加视觉倾角时的原始 MeshToActor 变换，避免在回正过渡期内重新激活技能时污染 CAS 相对偏移推导。 */
	UE_API bool TryGetBaseMeshToActorTransform(const USkeletalMeshComponent& Mesh, FTransform& OutTransform) const;

	/** 查询当前 Actor 的 ChaosMover 同步状态是否已激活指定的双人协同移动会话。 */
	UE_API bool IsPairedMovementActiveForSession(uint32 SessionIdLow32) const;

	/** 权威端以统一会话配置启动双人协同 CAS，记录复制门控、分阶段 CAS 映射与特写镜头配置，并在全员同步起播。 */
	UE_API bool StartPairedContextualAnimScene(
		const FContextualAnimSceneBindings& InBindings,
		uint64 PairedSessionId,
		const FPairedSceneSessionConfig& InSessionConfig);

	/** 权威端在同一配对会话内热切为新 CAS（如推墙切换循环 CAS 或进入贴墙终结 CAS），不中断会话且保留时间窗与复制门控。 */
	UE_API bool SwitchPairedContextualAnimScene(
		const FContextualAnimSceneBindings& InBindings,
		uint64 PairedSessionId,
		bool bLoopAnimation,
		bool bIsWallFinish = false);

	/** 配置当前会话的 CAS 与导演特写镜头参数（供会话启动同步与单元测试调用）。 */
	UE_API void ConfigurePairedSessionConfig(const FPairedSceneSessionConfig& InSessionConfig);

	/** 配置贴墙终结特写镜头参数（写入当前会话配置的 WallFinishCameraShot 并启用墙侧镜像符号）。 */
	UE_API void ConfigureWallFinishCameraShotParams(FGameplayTag ShotTag, int32 PriorityOverride, bool bApplyToFollower);

	/** 按当前会话活跃态与演出阶段（Active / WallFinish），对称推入、切换或回收本 Actor 上的本地导演特写镜头。 */
	UE_API void SyncPairedCameraShot(
		bool bSessionActive,
		EPairedMovementPhase Phase,
		EPairedWallState WallState,
		AActor* LeaderActor,
		AActor* FollowerActor);

	/** 贴墙终结特写镜头便捷同步入口，转发至 SyncPairedCameraShot。 */
	UE_API void SyncWallFinishCameraShot(bool bShouldBeActive, EPairedWallState WallState, AActor* LeaderActor, AActor* FollowerActor);

	/** 立即回收本组件当前持有的双人交互特写镜头句柄。 */
	UE_API void PopPairedCameraShot();

	/** 回收贴墙终结特写镜头句柄（转发至 PopPairedCameraShot）。 */
	void PopWallFinishCameraShot() { PopPairedCameraShot(); }

	/** 返回本组件当前是否持有活跃的双人交互特写镜头句柄。 */
	bool HasActivePairedCameraShot() const { return ActiveCameraShotHandle.IsValid(); }

	/** 返回本组件当前是否持有活跃的贴墙终结特写镜头句柄。 */
	bool HasActiveWallFinishCameraShot() const { return HasActivePairedCameraShot(); }

	/** 返回当前是否正处于会话内 CAS 热切过程中（供技能监听 OnLeftSceneDelegate 忽略旧场景离场回调）。 */
	bool IsSwitchingPairedScene() const { return bIsSwitchingPairedScene; }

	/** 权威端或本地强制停止当前活跃的双人协同 CAS（优先 EarlyOut 广播全员，残留时回退 LeaveScene）。 */
	UE_API void StopPairedContextualAnimScene();

	//~Begin UActorComponent Interface
	UE_API virtual void InitializeComponent() override;
	UE_API virtual void UninitializeComponent() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

protected:
	//~Begin UContextualAnimSceneActorComponent Interface
	UE_API virtual void OnTickPose(class USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion) override;
	UE_API virtual void AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets) override;
	UE_API virtual void OnRep_Bindings() override;
	UE_API virtual bool CanLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	UE_API virtual void OnPreLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	UE_API virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	//~End UContextualAnimSceneActorComponent Interface

private:
	UFUNCTION()
	void OnMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	uint32 ResolveActiveMoverSessionIdLow32() const;
	void CacheMoverTimelineFrames(uint32 SessionIdLow32);
	void TryPlayReplicatedPairedScene();
	bool TrySwitchLocalPairedSceneOnClient(UContextualAnimSceneAsset& TargetSceneAsset, EPairedWallState TargetWallState, EPairedMovementPhase TargetPhase, int32 TriggerFrame);
	void LeavePairedSceneLocallyForAllParticipants();
	AActor* ResolvePairedPartnerActor() const;
	FPairedSceneSessionConfig ResolveEffectiveSessionConfig() const;
	bool ResolveDesiredCameraShot(EPairedMovementPhase Phase, EPairedWallState WallState, FPairedCameraShotConfig& OutShotConfig, float& OutScalarParam) const;
	void SyncCameraShotFromCurrentMoverState();
	UContextualAnimSceneAsset* ResolveSessionSceneAssetForState(EPairedWallState WallState, EPairedMovementPhase Phase) const;
	bool HasWallSceneMapping() const;
	void PreloadSessionSceneAnimations();
	void ReleasePreloadedSessionSceneAnimations();
	void ApplyPairedLegIKSuppression(USkinnedMeshComponent* SkinnedMeshComponent) const;
	void CaptureBaseMeshTransformIfNeeded(USkeletalMeshComponent* MeshComp);
	FQuat ComputeTargetVisualTiltQuat() const;
	void UpdateVisualMeshTilt(float DeltaTime);
	void RestoreBaseMeshTransformImmediate();
	void ConfigureActiveMontageForPairedMovement();
	void MaintainLoopingMontage();
	void ClearReplicatedPairedState();

	/** 标记由本组件门控的 CAS SceneId（0 表示无）。 */
	UPROPERTY(Transient, Replicated)
	uint8 ReplicatedPairedSceneId = 0;

	/** 对应 FPairedMovementSyncState::SessionId 的低 32 位，用于客户端门控等待物理同步就绪。 */
	UPROPERTY(Transient, Replicated)
	uint32 ReplicatedPairedSessionId = 0;

	/** 当前复制的场景是否属于贴墙终结单次播放阶段。 */
	UPROPERTY(Transient, Replicated)
	bool bReplicatedIsWallFinish = false;

	/** 本次会话聚合复制的 CAS 资产映射与分阶段特写镜头配置。 */
	UPROPERTY(Transient, Replicated)
	FPairedSceneSessionConfig ReplicatedSessionConfig;

	FPairedSceneSessionConfig ActiveSessionConfig;
	TWeakObjectPtr<UMoverComponent> CachedMover;
	TWeakObjectPtr<AActor> ActivePartnerActor;
	TWeakObjectPtr<USkeletalMeshComponent> TiltedMeshComponent;
	TWeakObjectPtr<UCameraStateComponent> ActiveCameraStateComp;
	FCameraShotHandle ActiveCameraShotHandle;
	FGameplayTag ActiveCameraShotTag;
	float ActiveCameraShotScalar = 0.0f;
	TSharedPtr<FStreamableHandle> SessionScenePreloadHandle;
	FTimerHandle ReplicatedSceneWaitTimer;
	double ReplicatedSceneDeadline = 0.0;
	FVector BaseMeshRelativeLocation = FVector::ZeroVector;
	FQuat BaseMeshRelativeQuat = FQuat::Identity;
	FQuat CurrentVisualTiltQuat = FQuat::Identity;
	uint32 ActivePairedSessionId = 0;
	int32 ObservedSessionStartFrame = INDEX_NONE;
	int32 ObservedSessionExpirationFrame = INDEX_NONE;
	int32 ConsecutiveInactiveFinalizeFrames = 0;
	bool bHasObservedMoverActiveForSession = false;
	bool bHasCapturedBaseMeshTransform = false;
	bool bPairedSceneActive = false;
	bool bActiveSceneLoops = true;
	bool bActiveSceneIsWallFinish = false;
	bool bIsSwitchingPairedScene = false;
};

#undef UE_API
