#pragma once

#include "YanChaosMoverBackend.h"
#include "YanChaosMoverSimulation.h"
#include "Throw/ThrowSimulationTypes.h"
#include "ThrowMoverSimulation.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UThrowComponent;

/** 将玩法仿真接入现有 Mover 后端，不修改通用模块的默认后端。 */
UCLASS(MinimalAPI, Within = MoverComponent)
class UThrowMoverBackend : public UYanChaosMoverBackendComponent
{
	GENERATED_BODY()

public:
	UE_API UThrowMoverBackend();

	//~Begin UChaosMoverBackendComponent Interface
	UE_API virtual void ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData) override;
	//~End UChaosMoverBackendComponent Interface

protected:
	//~Begin UChaosMoverBackendComponent Interface
	UE_API virtual void InitSimulation() override;
	//~End UChaosMoverBackendComponent Interface

private:
	TWeakObjectPtr<UThrowComponent> ThrowComponent;
};

/**
 * 双人投技仿真。双方必须使用本类，且位于同一 solver。
 * 首次进入 OnPreSimulationTick 时复制双方旧状态，计算两份结果后才允许任一方推进。
 * 配对缓存仅用于同一帧的线程交接；跨帧玩法数据全部位于 FThrowSyncState。
 */
UCLASS(MinimalAPI)
class UThrowMoverSimulation : public UYanChaosMoverSimulation
{
	GENERATED_BODY()

public:
	/** 仅供游戏线程输出结算记录关联同一仿真生命周期内的对手。 */
	UE_API UThrowComponent* GetPairedThrowComponent_GameThread() const;

protected:
	//~Begin UChaosMoverSimulation Interface
	UE_API virtual void OnInit() override;
	UE_API virtual void OnDeinit() override;
	UE_API virtual void OnPreSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData) override;
	UE_API virtual void OnSimulationTick(const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData) override;
	UE_API virtual void OnPostSimulationTick(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData) override;
	UE_API virtual void OnModifyContacts(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData, Chaos::FCollisionContactModifier& Modifier) override;
	//~End UChaosMoverSimulation Interface

private:
	// 仅在配对锁内、物理模拟开始前读取；不访问游戏线程 Actor 状态。
	FThrowParticipantSnapshot CaptureParticipant() const;
	FThrowSyncState ResolvePair(const FMoverTimeStep& TimeStep);

	int32 PairId = 0;
	int32 FighterSlot = INDEX_NONE;
	FThrowRules Rules;
	bool bRegisteredForThrows = false;
	FThrowSyncState FrameThrowState;
};

#undef UE_API
