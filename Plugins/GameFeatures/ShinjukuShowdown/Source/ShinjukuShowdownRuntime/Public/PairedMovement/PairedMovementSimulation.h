#pragma once

#include "CoreMinimal.h"
#include "PairedMovement/PairedMovementTypes.h"
#include "UObject/ObjectKey.h"
#include "YanChaosMoverBackend.h"
#include "YanChaosMoverSimulation.h"

#include "PairedMovementSimulation.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/**
 * 双人协同移动内部后端：
 * 1. 自动将 FPairedMovementSyncState 注册为 Mover 持久同步状态；
 * 2. 在游戏线程 ConsumeOutputData 缓存最新配对状态；
 * 3. 在游戏线程 ProduceInputData 将同世界同会话搭档加入 CollisionQueryParams 忽略列表，
 *    防止地面扫描与防穿模查询误把搭档胶囊当作地面或障碍物。
 */
UCLASS(MinimalAPI)
class UPairedMovementInnerBackend : public UYanChaosMoverBackend
{
	GENERATED_BODY()

public:
	UE_API UPairedMovementInnerBackend();

	/** 在游戏线程将同世界同会话搭档写入本地仿真查询忽略列表。 */
	UE_API void SyncPairedCollisionIgnoreToLocalSimInput(const FMoverTimeStep& TimeStep);

	//~Begin UObject Interface
	UE_API virtual void BeginDestroy() override;
	//~End UObject Interface

	//~Begin UChaosMoverBackend Interface
	UE_API virtual void StartBackend() override;
	UE_API virtual void StopBackend(EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void ProduceInputData(int32 PhysicsStep, int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData) override;
	UE_API virtual void ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData) override;
	UE_API virtual void OnSimulationRollback(const FMoverSyncState& NewSyncState, const FMoverTimeStep& NewBaseTimeStep, const FMoverTimeStep& InPreRollbackTimeStep) override;

protected:
	UE_API virtual void InitSimulation() override;
	//~End UChaosMoverBackend Interface

private:
	void RegisterActivePairedBackend();
	void UnregisterActivePairedBackend();
	FPairedMovementSyncState ResolvePairedStateForGameThread(const FMoverTimeStep& TimeStep) const;
	AActor* GetPairedOwnerActor() const;

	TObjectKey<const UWorld> PairedWorldKey;
	FPairedMovementSyncState CachedPairedState;
	bool bHasCachedPairedState = false;
	double LastPairedActiveWorldTime = -10.0;
	uint64 LastObservedPairedSessionId = 0;
};

/** 挂载在支持双人协同移动 Pawn 的 MoverComponent::BackendClass，接入 UPairedMovementInnerBackend。 */
UCLASS(MinimalAPI)
class UPairedMovementBackendComponent : public UYanChaosMoverBackendComponent
{
	GENERATED_BODY()

public:
	UE_API UPairedMovementBackendComponent();
};

/**
 * 双人协同移动物理仿真：
 * 1. 按 Chaos::FPhysicsSolver 登记活跃仿真实例；
 * 2. 主导方（Leader）在 DoSimulationTick 结束时向锁保护的 64 帧按 ServerFrame 索引环形历史缓冲写入末态，
 *    使跟随方（Follower）在并行仿真或回滚重模拟期间零数据竞争、精确按帧读取 Leader 位姿；
 * 3. 在物理单线程 OnModifyContacts 阶段禁用同会话互补角色之间的胶囊接触，同时完整保留双方与世界环境的物理碰撞。
 */
UCLASS(MinimalAPI)
class UPairedMovementSimulation : public UYanChaosMoverSimulation
{
	GENERATED_BODY()

public:
	/** 记录本仿真在权威 ConfirmedAction 驱动下最近一次确认的配对会话时间窗，用于在物理回滚落地到 Start+1 / End+1 时修补 closest-state 错帧。 */
	struct FConfirmedSessionRecord
	{
		uint64 SessionId = 0;
		int32 StartServerFrame = INDEX_NONE;
		int32 ExpirationServerFrame = INDEX_NONE;
		int32 EndedServerFrame = INDEX_NONE;
		FName LastActiveModeName = NAME_None;
		FPairedMovementSyncState LastActiveState;
	};

	/** 纯函数：判定回滚到 NewServerFrame 时是否因 UE bAllowRewindToClosestState 错取了启动前 Walking 状态而需要恢复已确认会话。 */
	static UE_API bool ShouldRestoreActivePairedStateOnRollback(
		const FConfirmedSessionRecord& Record,
		int32 NewServerFrame,
		const FMoverSyncState& CurrentSyncState);

	/** 纯函数：判定回滚到 NewServerFrame 时是否因 closest-state 错取了已结束会话前的活跃状态而需要清除。 */
	static UE_API bool ShouldClearEndedPairedStateOnRollback(
		const FConfirmedSessionRecord& Record,
		int32 NewServerFrame,
		const FMoverSyncState& CurrentSyncState);

	/** 纯函数：判定两名同会话互补角色是否仍处于会话刚结束后的短时胶囊防卡碰宽限窗口内（避免 B 离墙飞出瞬间撞上 A 胶囊）。 */
	static UE_API bool IsInPostExitPartnerGraceWindow(
		const FConfirmedSessionRecord& SelfRecord,
		const FConfirmedSessionRecord& OtherRecord,
		int32 CurrentServerFrame,
		int32 GraceFrames = 12);

	/** 记录指定 ServerFrame 的主导方帧末位姿与贴墙状态快照（供 DoSimulationTick 与单元测试调用）。 */
	UE_API void RecordLeaderFrameSnapshot(
		uint64 SessionId,
		int32 ServerFrame,
		const FVector& Location,
		const FVector& Velocity,
		const FVector& Direction,
		EPairedWallState WallState = EPairedWallState::None,
		const FVector& WallNormal = FVector::ZeroVector,
		float Speed = 0.0f,
		bool bSessionEnded = false,
		EPairedMovementPhase Phase = EPairedMovementPhase::Active,
		int32 ExpirationServerFrame = INDEX_NONE,
		bool bStationary = false);

	/** 清除指定 ServerFrame 的主导方快照，避免回滚后残留陈旧帧数据。 */
	UE_API void ClearLeaderFrameSnapshot(int32 ServerFrame);

	/** 从当前仿真实例自身环形历史缓冲读取精确匹配 SessionId 与 TargetServerFrame 的快照。 */
	UE_API bool TryReadRecordedLeaderSnapshot(
		uint64 SessionId,
		int32 TargetServerFrame,
		FVector& OutLocation,
		FVector& OutVelocity,
		FVector& OutDirection) const;

	/** 从当前仿真实例自身环形历史缓冲读取完整快照（含贴墙状态、墙面外法线与原地锁位标记）。 */
	UE_API bool TryReadRecordedLeaderSnapshot(
		uint64 SessionId,
		int32 TargetServerFrame,
		FVector& OutLocation,
		FVector& OutVelocity,
		FVector& OutDirection,
		EPairedWallState& OutWallState,
		FVector& OutWallNormal,
		bool* OutStationary = nullptr) const;

	/**
	 * 在物理线程按 SessionId 与 ServerFrame 查询同一 Solver 下主导方（Leader）上一完整物理帧（CurrentServerFrame - 1）的位姿。
	 * 严禁读取 CurrentServerFrame，避免 Chaos::PhysicsParallelFor 多核调度先后次序差异在客户端与服务端之间引入非确定性分叉。
	 */
	UE_API bool TryGetLeaderState_PhysicsThread(
		uint64 SessionId,
		int32 CurrentServerFrame,
		FVector& OutLocation,
		FVector& OutVelocity,
		FVector& OutDirection,
		bool& bOutAlreadyTickedThisFrame) const;

	/** 在物理线程查询同一 Solver 下主导方上一完整物理帧的位姿及贴墙/锁位状态。 */
	UE_API bool TryGetLeaderState_PhysicsThread(
		uint64 SessionId,
		int32 CurrentServerFrame,
		FVector& OutLocation,
		FVector& OutVelocity,
		FVector& OutDirection,
		EPairedWallState& OutWallState,
		FVector& OutWallNormal,
		bool& bOutAlreadyTickedThisFrame,
		float* OutSpeed = nullptr,
		EPairedMovementPhase* OutPhase = nullptr,
		int32* OutExpirationServerFrame = nullptr,
		bool* OutStationary = nullptr) const;

	/** 在物理线程查询主导方是否已在上一完整物理帧（CurrentServerFrame - 1）结束本次配对会话，并返回离开前的末运动状态供跟随方同步飞出。 */
	UE_API bool TryGetLeaderSessionEnded_PhysicsThread(
		uint64 SessionId,
		int32 CurrentServerFrame,
		FVector& OutDirection,
		float& OutSpeed,
		EPairedWallState& OutWallState,
		FVector& OutWallNormal) const;

protected:
	//~Begin UChaosMoverSimulation Interface
	UE_API virtual void OnInit() override;
	UE_API virtual void OnDeinit() override;
	UE_API virtual void ApplyAction_Internal(const TInstancedStruct<FNetworkPhysicsActionPayload>& ActionInstance) override;
	UE_API virtual void OnSimulationRollback(const FMoverTimeStep& NewTimeStep, const FMoverSyncState& PrevSyncState) override;
	UE_API virtual void DoSimulationTick(const FMoverTimeStep& TimeStep, FMoverTickStartData& StartData, FMoverTickEndData& EndData) override;
	UE_API virtual void OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) override;
	//~End UChaosMoverSimulation Interface

private:
	struct FLeaderFrameSnapshot
	{
		uint64 SessionId = 0;
		int32 ServerFrame = INDEX_NONE;
		FVector Location = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Direction = FVector::ForwardVector;
		EPairedWallState WallState = EPairedWallState::None;
		EPairedMovementPhase Phase = EPairedMovementPhase::Active;
		FVector WallNormal = FVector::ZeroVector;
		float Speed = 0.0f;
		int32 ExpirationServerFrame = INDEX_NONE;
		bool bSessionEnded = false;
		bool bStationary = false;
	};

	static constexpr int32 LeaderHistoryCapacity = 64;

	void CollectPairedPartners_PhysicsThread(const FMoverTimeStep& TimeStep, TArray<const UPairedMovementSimulation*, TInlineAllocator<4>>& OutPartners) const;

	// 受模块静态锁保护的 64 帧环形历史缓冲（按 ServerFrame 索引）。
	FLeaderFrameSnapshot LeaderHistory[LeaderHistoryCapacity];

	// 仅物理线程访问：记录本实例最近一次权威确认的配对会话时间窗。
	FConfirmedSessionRecord ConfirmedSession;
};

#undef UE_API
