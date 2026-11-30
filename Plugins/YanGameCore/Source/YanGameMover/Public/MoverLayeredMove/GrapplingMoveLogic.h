#pragma once

#include "LayeredMoveBase.h"

#include "GrapplingMoveLogic.generated.h"

#define UE_API YANGAMEMOVER_API

class UMoverComponent;

/** 从预测输入中读取锚点并生成牵引速度的分层移动。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UGrappleLayeredMoveLogic : public ULayeredMoveLogic
{
	GENERATED_BODY()

public:
	/** 在 Mover 上注册本分层移动；重复注册由 Mover 忽略。 */
	static UE_API void RegisterWithMover(UMoverComponent* Mover);

	/** 朝锚点方向施加的主动拉力加速度（cm/s²）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Grappling", meta = (ClampMin = "0"))
	float PullAcceleration = 3000.f;

	/** 计入重力后的合速度上限（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Grappling", meta = (ClampMin = "0"))
	float MaxSwingSpeed = 2500.f;

protected:
	//~Begin ULayeredMoveLogic Interface
	UE_API virtual bool GenerateMove_Implementation(const FMoverTimeStep& TimeStep, UMoverBlackboard* SimBlackboard, const FMoverTickStartData& StartState, FProposedMove& OutProposedMove) override;
	//~End ULayeredMoveLogic Interface
};

#undef UE_API
