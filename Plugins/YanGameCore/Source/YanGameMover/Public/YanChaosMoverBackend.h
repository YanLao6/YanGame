#pragma once

#include "ChaosMover/Backends/ChaosMoverBackend.h"
#include "ChaosMover/Backends/ChaosMoverBackendComponent.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"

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

	//~Begin UChaosMoverBackend Interface
	UE_API virtual void ProduceInputData(int32 PhysicsStep, int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData) override;
	UE_API virtual void ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData) override;
	UE_API virtual void FinalizeFrame(double ResultsTimeInMs) override;

protected:
	UE_API virtual void InitSimulation() override;
	//~End UChaosMoverBackend Interface

private:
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
UCLASS(MinimalAPI, Within = MoverComponent)
class UYanChaosMoverBackendComponent : public UChaosMoverBackendComponent
{
	GENERATED_BODY()

public:
	UE_API UYanChaosMoverBackendComponent();
};

#undef UE_API
