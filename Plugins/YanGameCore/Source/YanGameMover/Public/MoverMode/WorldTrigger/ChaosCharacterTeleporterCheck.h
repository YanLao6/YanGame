#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "MoverSimulationTypes.h"

#include "ChaosCharacterTeleporterCheck.generated.h"

#define UE_API YANGAMEMOVER_API

struct FYanWorldTeleportEffect;
struct FWorldTriggerInputs;
class UYanChaosMoverSimulation;

/**
 * UChaosCharacterTeleporterCheck - 传送门：校验角色确实处于入口门范围内，并按登记快照计算出口位姿与速度。
 *
 * 输入包提供入口 ID 与请求序号。仿真根据登记快照和同步状态裁决入门侧、出口与传送位姿。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosCharacterTeleporterCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API UChaosCharacterTeleporterCheck(const FObjectInitializer& ObjectInitializer);

	/** 传送时切入的运动模式；出口通常有推出速度，切入空中模式免得地面约束把它吃掉 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Teleporter")
	FName TransitionToMode = FName("Falling");

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;
	//~End UBaseMovementModeTransition Interface

	/** 在 Transition 求值前登记入口附近的新请求，供物理入门稍晚的仿真步使用。 */
	static void UpdatePendingRequest(const UYanChaosMoverSimulation& Simulation, const FMoverTimeStep& TimeStep,
		const FWorldTriggerInputs* Inputs, FMoverSyncState& SyncState);

private:
	friend class FYanWorldTriggerSecurityTest;

	bool ResolveTeleport(const FSimulationTickParams& Params, FYanWorldTeleportEffect& OutEffect) const;
};

#undef UE_API
