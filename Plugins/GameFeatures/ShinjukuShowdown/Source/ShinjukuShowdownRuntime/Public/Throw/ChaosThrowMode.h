#pragma once

#include "ChaosMover/Character/Modes/ChaosFlyingMode.h"
#include "ChaosThrowMode.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 根据投技历史状态生成物理速度，保留世界碰撞；不移动游戏线程 Actor。 */
UCLASS(MinimalAPI, Blueprintable, EditInlineNew, DefaultToInstanced)
class UChaosThrowMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	UE_API UChaosThrowMode(const FObjectInitializer& ObjectInitializer);
	UE_API static const FName ModeName;

	/** 约束恢复速度，避免网络纠正后瞬间产生无界速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ForceUnits = "cm/s"))
	float MaxCorrectionSpeed = 3000.0f;

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	//~End UBaseMovementMode Interface
};

#undef UE_API
