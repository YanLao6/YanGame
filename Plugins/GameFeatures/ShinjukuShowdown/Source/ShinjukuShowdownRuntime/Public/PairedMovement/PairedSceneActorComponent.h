#pragma once

#include "ContextualAnimSceneActorComponent.h"
#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "MoverSimulationTypes.h"

#include "PairedSceneActorComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;
class UContextualAnimSceneAsset;
class UMoverComponent;

/**
 * 通用双人协同移动 CAS 适配组件：
 * 1. 自动从双人 CAS 资产首帧 MeshToScene 与骨骼变换推导跟随方相对主导方的偏移与朝向偏角；
 * 2. 服务端启动/停止双人 CAS 并复制极简会话门控状态，客户端等待双方 ChaosMover 同步状态进入匹配 SessionId 后再起播；
 * 3. 起播时禁用蒙太奇自身 RootMotion 消费（由 ChaosMover 统一驱动胶囊）、断开 MontageSync 防止时长差异触发提前离场、
 *    支持按配置循环维持，并在离场时短混出快切退出。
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

	/** 查询当前 Actor 的 ChaosMover 同步状态是否已激活指定的双人协同移动会话。 */
	UE_API bool IsPairedMovementActiveForSession(uint32 SessionIdLow32) const;

	/** 权威端启动双人协同 CAS，记录复制门控元数据并在全员同步起播。 */
	UE_API bool StartPairedContextualAnimScene(const FContextualAnimSceneBindings& InBindings, uint64 PairedSessionId, bool bLoopAnimation);

	/** 权威端或本地强制停止当前活跃的双人协同 CAS（优先 EarlyOut 广播全员，残留时回退 LeaveScene）。 */
	UE_API void StopPairedContextualAnimScene();

	//~Begin UActorComponent Interface
	UE_API virtual void InitializeComponent() override;
	UE_API virtual void UninitializeComponent() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

protected:
	//~Begin UContextualAnimSceneActorComponent Interface
	UE_API virtual void OnTickPose(class USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion) override;
	UE_API virtual void AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets) override;
	UE_API virtual void OnRep_Bindings() override;
	UE_API virtual bool CanLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	UE_API virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	//~End UContextualAnimSceneActorComponent Interface

private:
	UFUNCTION()
	void OnMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	uint32 ResolveActiveMoverSessionIdLow32() const;
	void CacheMoverTimelineFrames(uint32 SessionIdLow32);
	void TryPlayReplicatedPairedScene();
	void ConfigureActiveMontageForPairedMovement();
	void MaintainLoopingMontage();
	void ClearReplicatedPairedState();

	/** 标记由本组件门控的 CAS SceneId（0 表示无）。 */
	UPROPERTY(Transient, Replicated)
	uint8 ReplicatedPairedSceneId = 0;

	/** 对应 FPairedMovementSyncState::SessionId 的低 32 位，用于客户端门控等待物理同步就绪。 */
	UPROPERTY(Transient, Replicated)
	uint32 ReplicatedPairedSessionId = 0;

	/** 是否在会话存续期间循环维持 CAS 蒙太奇。 */
	UPROPERTY(Transient, Replicated)
	bool bReplicatedLoopAnimation = true;

	TWeakObjectPtr<UMoverComponent> CachedMover;
	FTimerHandle ReplicatedSceneWaitTimer;
	double ReplicatedSceneDeadline = 0.0;
	uint32 ActivePairedSessionId = 0;
	int32 ObservedSessionStartFrame = INDEX_NONE;
	int32 ObservedSessionExpirationFrame = INDEX_NONE;
	int32 ConsecutiveInactiveFinalizeFrames = 0;
	bool bHasObservedMoverActiveForSession = false;
	bool bPairedSceneActive = false;
	bool bActiveSceneLoops = true;
};

#undef UE_API
