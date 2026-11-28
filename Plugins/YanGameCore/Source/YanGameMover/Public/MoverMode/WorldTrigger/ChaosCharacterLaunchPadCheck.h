#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "MoverSimulationTypes.h"

#include "ChaosCharacterLaunchPadCheck.generated.h"

#define UE_API YANGAMEMOVER_API

struct FChaosMoverSimulationDefaultInputs;
struct FYanLaunchPadRegistration;
struct FYanWorldLaunchEffect;
struct FYanWorldTriggerState;
class FYanWorldTriggerRegistry;

/**
 * UChaosCharacterLaunchPadCheck - 发射板：校验角色处于触发球范围内，并按登记快照计算叠加速度后切入空中模式。
 *
 * 由 FWorldTriggerInputs::bWantsWorldLaunch 触发，输入包仅携带发射板 TriggerId 与请求序号；
 * 物理线程从 UYanChaosMoverSimulation 缓存的 FYanWorldTriggerRegistry 快照中复核位置与下坠门槛，
 * 再结合同步状态中的 Pawn 朝向同构算出弹射速度，防止客户端伪造任意速度向量或原地重复叠速。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosCharacterLaunchPadCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API UChaosCharacterLaunchPadCheck(const FObjectInitializer& ObjectInitializer);

	/** 弹射后切入的运动模式 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LaunchPad")
	FName TransitionToMode = FName("Falling");

	/** 驻留按真实胶囊和触发球判断，不使用网络或速度容差。 */
	static UE_API bool IsWithinReleaseBounds(const FMoverDefaultSyncState& SyncState, const FChaosMoverSimulationDefaultInputs* SimInputs, const FYanLaunchPadRegistration& Pad);

	/** 在仿真步末更新实际驻留及容差带防重状态。 */
	static UE_API void UpdateLaunchResidencies(FYanWorldTriggerState& State, const FMoverDefaultSyncState& SyncState,
		const FChaosMoverSimulationDefaultInputs* SimInputs, const FYanWorldTriggerRegistry& Registry);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;
	//~End UBaseMovementModeTransition Interface

private:
	bool ResolveLaunch(const FSimulationTickParams& Params, FYanWorldLaunchEffect& OutEffect) const;
};

#undef UE_API
