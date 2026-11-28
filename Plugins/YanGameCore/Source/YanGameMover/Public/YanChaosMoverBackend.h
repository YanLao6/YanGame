#pragma once

#include "ChaosMover/Backends/ChaosMoverBackend.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"

#include "YanChaosMoverBackend.generated.h"

#define UE_API YANGAMEMOVER_API

/**
 * 项目 Mover 后端。
 *
 * 仿真类由后端在构造期决定且不对外暴露，故替换仿真实现只能经由后端子类。
 */
UCLASS(MinimalAPI, Within = MoverComponent)
class UYanChaosMoverBackendComponent : public UChaosMoverBackendComponent
{
	GENERATED_BODY()

public:
	UE_API UYanChaosMoverBackendComponent();
	//~Begin UChaosMoverBackendComponent Interface
	UE_API virtual void ProduceInputData(int32 PhysicsStep, int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData) override;
	UE_API virtual void ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData) override;
	UE_API virtual void FinalizeFrame(double ResultsTimeInMs) override;

protected:
	UE_API virtual void InitSimulation() override;
	//~End UChaosMoverBackendComponent Interface

private:
	FTeleportPresentationState TeleportPresentation;
	int32 LastPublishedLaunchRequestId = 0;
	TArray<int32, TInlineAllocator<32>> PublishedBlinkRequestIds;
	float AppliedTeleportCameraYaw = 0.f;
};

#undef UE_API
