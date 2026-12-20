#pragma once

#include "ChaosMover/Backends/ChaosMoverBackend.h"
#include "ChaosMover/Backends/ChaosMoverBackendComponent.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "UObject/ObjectKey.h"

#include "YanChaosMoverBackend.generated.h"

#define UE_API YANGAMEMOVER_API

/**
 * 项目 Mover 内部后端实现。
 *
 * 负责绑定 UYanChaosMoverSimulation，并处理服务端本地信任输入与世界触发器表现同步。
 */
UCLASS(MinimalAPI)
class UYanChaosMoverBackend : public UChaosMoverBackend
{
	GENERATED_BODY()

public:
	UE_API UYanChaosMoverBackend();

	/** 在游戏线程将同世界活跃配对角色注入本地仿真查询忽略列表，屏蔽互扫吸顶。 */
	UE_API void SyncPairCollisionIgnoreToLocalSimInput(double CurrentSimTimeMs);

	/** 在游戏线程按场景锁状态过滤本地仿真输入队列。 */
	UE_API void FilterSceneLocalSimInput(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData);

	//~Begin UObject Interface
	UE_API virtual void BeginDestroy() override;
	//~End UObject Interface

	//~Begin UChaosMoverBackend Interface
	UE_API virtual void StartBackend() override;
	UE_API virtual void StopBackend(EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void ProduceInputData(int32 PhysicsStep, int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData) override;
	UE_API virtual void ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData) override;
	UE_API virtual void FinalizeFrame(double ResultsTimeInMs) override;

protected:
	UE_API virtual void InitSimulation() override;
	//~End UChaosMoverBackend Interface

private:
	// 仅游戏线程维护同世界活跃后端登记与缓存状态。
	void RegisterActiveBackend();
	void UnregisterActiveBackend();
	void ResetCachedSimStates();
	FWallDragPairContactState ResolvePairContactStateForGameThread(double CurrentSimTimeMs) const;
	AActor* GetOwnerActor() const;

	TObjectKey<const UWorld> RegisteredWorldKey;
	FWallDragPairContactState CachedPairContactState;
	TOptional<FContextualSceneMovementState> CachedSceneState;
	FName CachedMovementMode = NAME_None;
	bool bHasConsumedOutput = false;
	FTeleportPresentationState TeleportPresentation;
	int32 LastPublishedLaunchRequestId = 0;
	TArray<int32, TInlineAllocator<32>> PublishedBlinkRequestIds;
	float AppliedTeleportCameraYaw = 0.f;
};

/**
 * 项目 Mover 后端组件。
 *
 * 通过 InnerBackendClass 指定 UYanChaosMoverBackend，将自定义仿真接入 Actor 上的 MoverComponent。
 */
UCLASS(MinimalAPI)
class UYanChaosMoverBackendComponent : public UChaosMoverBackendComponent
{
	GENERATED_BODY()

public:
	UE_API UYanChaosMoverBackendComponent();
};

#undef UE_API
