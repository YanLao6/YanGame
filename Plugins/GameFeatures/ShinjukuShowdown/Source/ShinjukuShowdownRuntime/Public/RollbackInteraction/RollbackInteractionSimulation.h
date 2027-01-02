#pragma once

#include "ChaosMover/Character/Modes/ChaosFlyingMode.h"
#include "CoreMinimal.h"
#include "PairedMovement/PairedMovementSimulation.h"
#include "RollbackInteraction/RollbackInteractionTypes.h"

#include "RollbackInteractionSimulation.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class URollbackInteractionComponent;

/**
 * 通用回滚投技物理模式：
 * 根据 FRollbackInteractionSyncState 的目标位姿与朝向生成受限收敛速度，保留世界环境碰撞，
 * 并移除 Mover_IsInAir / Mover_IsFlying 标签防止动画蓝图底层误进 Falling。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosRollbackThrowMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosRollbackThrowMode(const FObjectInitializer& ObjectInitializer);

	/** 约束恢复速度，避免网络回滚纠正后瞬间产生无界速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction", meta = (ClampMin = "1", ForceUnits = "cm/s"))
	float MaxCorrectionSpeed = 3000.0f;

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 通用多人回滚交互内部后端：
 * 1. 自动注册 FRollbackInteractionSyncState 与 FPairedMovementSyncState 为持久复制同步状态；
 * 2. 在 GT ProduceInputData 注入 CombatantId、动作规则表与当前活跃搭档的碰撞查询忽略；
 * 3. 在 GT ConsumeOutputData 将最新（含回滚纠正后）的交互状态与配对状态转发给 URollbackInteractionComponent。
 */
UCLASS(MinimalAPI)
class URollbackInteractionInnerBackend : public UPairedMovementInnerBackend
{
	GENERATED_BODY()

public:
	UE_API URollbackInteractionInnerBackend();

	//~Begin UChaosMoverBackend Interface
	UE_API virtual void ProduceInputData(int32 PhysicsStep, int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData) override;
	UE_API virtual void FinalizeFrame(double ResultsTimeInMs) override;

protected:
	UE_API virtual void InitSimulation() override;
	//~End UChaosMoverBackend Interface

private:
	TWeakObjectPtr<URollbackInteractionComponent> InteractionComponent;
};

/** 挂载在支持通用多人回滚交互 Pawn 的 MoverComponent::BackendClass，接入 URollbackInteractionInnerBackend。 */
UCLASS(MinimalAPI)
class URollbackInteractionBackendComponent : public UPairedMovementBackendComponent
{
	GENERATED_BODY()

public:
	UE_API URollbackInteractionBackendComponent();
};

/**
 * 通用多人回滚交互物理仿真（继承 UPairedMovementSimulation 复用全部双人推人/贴墙/跟随能力）：
 * 1. 每名角色维护自身 128 帧不可变环形历史快照（按 ServerFrame 索引），仅在自身 DoSimulationTick 末与 OnSimulationRollback 写入；
 * 2. OnPreSimulationTick 在 Solver 级锁内仅读取同 Solver 全员的 ServerFrame - 1 不可变快照，按 CombatantId 确定性执行一次
 *    RollbackInteraction::StepWorld 并缓存本帧全员结果，彻底杜绝 Chaos::PhysicsParallelFor 跨 Sim 数据竞争；
 * 3. Throw 样式自动路由至 UChaosRollbackThrowMode；PairedCarry 样式同帧写入/晋升/清空 FPairedMovementSyncState 并复用全部现有模式；
 * 4. 在物理单线程 OnModifyContacts 中屏蔽任意活跃交互搭档（Throw 或 PairedCarry）之间的胶囊碰撞。
 */
UCLASS(MinimalAPI)
class URollbackInteractionSimulation : public UPairedMovementSimulation
{
	GENERATED_BODY()

public:
	static constexpr int32 CombatantHistoryCapacity = 128;

	/** 手动写入指定物理帧的战斗角色快照（供仿真流程与异步线程安全单元测试调用）。 */
	UE_API void RecordCombatantSnapshot(const FRollbackCombatantSnapshot& Snapshot);

	/**
	 * 根据单边权威回滚快照镜像同步搭档在 PreRewindFrame 的历史配对态（应对双 Actor 独立网络通道分包到达导致的单边回滚撕裂）：
	 * - 若本方恢复为有效配对态而搭档尚未对齐同一会话，则镜像对齐搭档配对字段，防止 StepWorld 误判非法配对而双双清零；
	 * - 若本方被权威从旧配对会话否决回 Idle，则同步清理搭档残留的同一旧会话。
	 */
	static UE_API void MirrorPartnerSnapshotOnRollback(
		int32 PreRewindFrame,
		const FRollbackInteractionSyncState* PrevSelfState,
		const FRollbackCombatantSnapshot& RewoundSelfSnap,
		FRollbackCombatantSnapshot& InOutPartnerSnap);

	/** 读取自身环形历史缓冲中精确匹配 TargetServerFrame 的快照。 */
	UE_API bool TryReadCombatantSnapshot(int32 TargetServerFrame, FRollbackCombatantSnapshot& OutSnapshot) const;

	/** 在游戏线程按 CombatantId 查找同世界活跃交互组件（用于表现配对与权威结算）。 */
	static UE_API AActor* FindCombatantActorById_GameThread(const UWorld* World, uint32 CombatantId);

protected:
	//~Begin UChaosMoverSimulation Interface
	UE_API virtual void OnInit() override;
	UE_API virtual void OnDeinit() override;
	UE_API virtual void OnSimulationRollback(const FMoverTimeStep& NewTimeStep, const FMoverSyncState& PrevSyncState) override;
	UE_API virtual void OnPreSimulationTick(FChaosMoverPreSimContext& Context) override;
	UE_API virtual void OnSimulationTick(const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartData, FMoverTickEndData& EndData) override;
	UE_API virtual void DoSimulationTick(const FMoverTimeStep& TimeStep, FMoverTickStartData& StartData, FMoverTickEndData& EndData) override;
	UE_API virtual void OnPostSimulationTick(FChaosMoverPostSimContext& Context) override;
	UE_API virtual void OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) override;
	//~End UChaosMoverSimulation Interface

private:
	FRollbackCombatantSnapshot BuildSnapshotFromCurrentState(
		int32 CapturedFrame,
		const FMoverSyncState& SyncState,
		const FMoverInputCmdContext& InputCmd) const;

	bool ResolveStepResult(const FMoverTimeStep& TimeStep, FRollbackCombatantStepResult& OutResult);
	void ApplyPairedCarryBridge(const FMoverTimeStep& TimeStep, const FRollbackCombatantStepResult& StepResult);
	void ApplyPairedCarryExitLaunch(FMoverSyncState& SyncState, const FPairedMovementSyncState& EndingPairedState);

	// 按 ServerFrame 索引的 128 帧环形快照缓冲（仅在锁内读写）。
	FRollbackCombatantSnapshot CombatantHistory[CombatantHistoryCapacity];

	// 本物理步解析出的交互结果，仅在同物理步 OnPre -> OnSim -> OnPost -> OnModifyContacts 间传递。
	FRollbackCombatantStepResult FrameStepResult;
	bool bHasFrameStepResult = false;
	uint32 CachedCombatantId = 0;
};

#undef UE_API
