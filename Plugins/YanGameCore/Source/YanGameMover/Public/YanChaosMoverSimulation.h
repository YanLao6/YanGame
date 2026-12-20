#pragma once

#include "ChaosMover/ChaosMoverSimulation.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"

#include "YanChaosMoverSimulation.generated.h"

#define UE_API YANGAMEMOVER_API

class FYanWorldTriggerRegistry;
class FYanMoverAbilityAuth;

/** 从物理线程送到后端的移动结果；TriggerId 为零表示技能 Blink 已结束，非零表示发射板已施力。 */
USTRUCT()
struct FMovementRequestResult : public FMoverSimulationEventData
{
	GENERATED_BODY()

	FMovementRequestResult() = default;
	FMovementRequestResult(const FMoverTimeStep& TimeStep, const int32 InRequestId, const int32 InTriggerId = 0)
		: FMoverSimulationEventData(TimeStep), RequestId(InRequestId), TriggerId(InTriggerId) {}

	int32 RequestId = 0;
	int32 TriggerId = 0;

	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }

	virtual bool IsEqual(const FMoverSimulationEventData& Other, const int32 ServerFrameDiffTolerance) const override
	{
		const auto* Result = Other.CastTo<FMovementRequestResult>();
		return Result && RequestId == Result->RequestId && TriggerId == Result->TriggerId
			&& FMoverSimulationEventData::IsEqual(Other, ServerFrameDiffTolerance);
	}
};

template <>
struct TStructOpsTypeTraits<FMovementRequestResult> : public TStructOpsTypeTraitsBase2<FMovementRequestResult>
{
	enum { WithCopy = true };
};

/**
 * 项目角色 Mover 仿真。
 *
 * 在基类的接触修改阶段追加一条角色间规则：两名角色相撞时，只有主动接近的一方参与
 * 冲量交换，被动一方按无限质量求解，因而不会被撞开。碰撞约束本身保留，阻挡、站位
 * 与角色对场景物件的交互均不受影响。
 *
 * 规则只读取双方的位置与速度，故两端仿真遍历同一接触对时结论一致，可安全参与重模拟。
 *
 * 另在每个物理步收尾时恢复 FYanFatigueState 各通道的疲劳度。恢复与当前运动模式无关，
 * 故放在仿真层统一处理，而非散落到各模式的 SimulationTick。
 */
UCLASS(MinimalAPI, BlueprintType)
class UYanChaosMoverSimulation : public UChaosMoverSimulation
{
	GENERATED_BODY()

public:
	const FYanWorldTriggerRegistry* GetWorldTriggerRegistry() const { return WorldTriggerRegistry.Get(); }
	void SetWorldTriggerRegistry(TSharedPtr<const FYanWorldTriggerRegistry> InRegistry) { WorldTriggerRegistry = MoveTemp(InRegistry); }

	TSharedPtr<FYanMoverAbilityAuth> GetAbilityAuth() const { return AbilityAuth; }
	UE_API void SetAbilityAuth(TSharedPtr<FYanMoverAbilityAuth> InAuth, bool bInEnforceAuth = true);

	/** 筛选远端意图并合入由本地后端提供的数据。 */
	static UE_API void BuildServerInputCollection(const FMoverDataCollection& Remote, const FMoverDataCollection& TrustedLocal, FMoverDataCollection& OutInputs);

	/** 从同步状态及活跃分层移动中解析当前生效的按墙摩擦配对接触禁用状态。 */
	static UE_API FWallDragPairContactState ResolveActivePairContactState(const FMoverSyncState& SyncState, double CurrentSimTimeMs);

	/** 判断当前同步状态与输入集合是否处于场景锁，需屏蔽常规移动输入与本地队列。 */
	static UE_API bool ShouldFilterSceneInputs(const FMoverSyncState& State, const FMoverTimeStep& TimeStep, const FMoverDataCollection& InputCollection, bool bRemoteInput, const FMoverDataCollection* LocalInputs = nullptr);

	/** 按场景锁规则过滤本地仿真输入队列，仅保留场景对齐、结束控制及蒙太奇根运动。 */
	static UE_API void FilterLocalSimInputForScene(FMoverDataCollection& LocalInputs);

	/** 将分层移动同步激活到当前步起始状态，使同帧后续 Transition 的 HasGameplayTag 立即生效。 */
	UE_API void ActivateImmediateLayeredMoveForCurrentTick(const TSharedPtr<FLayeredMoveBase>& Move, const FMoverTimeStep& TimeStep);

	/**
	 * 在物理线程按 SessionId 查询同一 Chaos::FPhysicsSolver 内攻方（Role == Attacker）的实时位姿。
	 * 若攻方在当前 ServerFrame 已完成 DoSimulationTick，则返回本帧末态并置 bOutAlreadyTickedThisFrame = true；
	 * 否则返回攻方当前帧初态并置 bOutAlreadyTickedThisFrame = false，供守方做 Tick 顺序无关补偿。
	 */
	UE_API bool TryGetCarryAttackerState_PhysicsThread(
		uint64 SessionId,
		int32 CurrentServerFrame,
		double CurrentSimTimeMs,
		FVector& OutLocation,
		FVector& OutVelocity,
		FVector& OutDirection,
		bool& bOutAlreadyTickedThisFrame) const;

	//~Begin UChaosMoverSimulation Interface
	UE_API virtual void ApplyAction_Internal(const TInstancedStruct<FNetworkPhysicsActionPayload>& ActionInstance) override;
	//~End UChaosMoverSimulation Interface

protected:
	//~Begin UChaosMoverSimulation Interface
	UE_API virtual void DoSimulationTick(const FMoverTimeStep& TimeStep, FMoverTickStartData& StartData, FMoverTickEndData& EndData) override;
	UE_API virtual void OnInit() override;
	UE_API virtual void OnDeinit() override;
	UE_API virtual void OnPreSimulationTick(FChaosMoverPreSimContext& Context) override;
	UE_API virtual void OnSimulationTick(const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartData, FMoverTickEndData& EndData) override;
	UE_API virtual void OnPostSimulationTick(FChaosMoverPostSimContext& Context) override;
	UE_API virtual void OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) override;
	//~End UChaosMoverSimulation Interface

	const FMoverSyncState* GetActiveStepEndSyncState() const { return ActiveStepEndData ? &ActiveStepEndData->SyncState : nullptr; }

private:
	struct FCarryAttackerFrameSnapshot
	{
		uint64  SessionId = 0;
		int32   ServerFrame = INDEX_NONE;
		FVector Location = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Direction = FVector::ForwardVector;
	};

	static constexpr int32 CarryAttackerHistoryCapacity = 64;

	// 仅在物理线程单线程接触修改阶段调用，用于查找同会话禁用接触的配对仿真。
	void CollectDisabledPartnerSimulations(double CurrentSimTimeMs, TArray<const UYanChaosMoverSimulation*, TInlineAllocator<4>>& OutPartners) const;

	TSharedPtr<const FYanWorldTriggerRegistry> WorldTriggerRegistry;
	TSharedPtr<FYanMoverAbilityAuth>           AbilityAuth;
	FMoverDataCollection StepRawInputs;
	FMoverTickEndData* ActiveStepEndData = nullptr;
	// 按 ServerFrame 索引的 64 帧环形历史缓冲：确保回滚重模拟（Resimulation）期间严格读取对应历史帧攻方位姿，绝不误读未来帧。
	FCarryAttackerFrameSnapshot CarryAttackerHistory[CarryAttackerHistoryCapacity];
	bool bEnforceAbilityAuth = false;
	bool bSceneAlignmentQueued = false;
};

#undef UE_API
