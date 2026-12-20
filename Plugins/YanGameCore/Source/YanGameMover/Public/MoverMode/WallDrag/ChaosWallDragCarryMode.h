#pragma once

#include "CoreMinimal.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "ChaosMover/Character/Modes/ChaosFlyingMode.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"

#include "ChaosWallDragCarryMode.generated.h"

#define UE_API YANGAMEMOVER_API

/**
 * 攻方抓持飞行异步运动模式：
 * 沿初始前冲方向高速飞行，消费玩家移动输入提供类下落受限空控转向（受转向角速度与总偏转角限制，
 * 禁止急停、后退与瞬间掉头），并保留与世界墙体和地面的真实碰撞。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosWallDragCarryMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosWallDragCarryMode(const FObjectInitializer& ObjectInitializer);

	/** 会话结束或超时后返回的常规运动模式。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag")
	FName ExitMovementMode = DefaultModeNames::Falling;

	/**
	 * 纯函数计算本物理步受控后的 3D 飞行航向：
	 * 仅消费垂直于当前水平前向的横向分量（忽略后退），按 CarryAirControlRatio、MaxCarryTurnRateDegPerSec
	 * 与 MaxTotalSteerAngleDegrees 钳制偏航，按 MaxPitchDegrees 钳制俯仰。
	 */
	static UE_API FVector ComputeSteeredCarryDirection(const FVector& InitialDirection, const FVector& CurrentDirection, const FVector& MoveInputWorld, const FRotator& ControlRotation, const FWallDragCarryParams& Params, float DeltaSeconds);

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 守方被抓持飞行异步运动模式：
 * 消费服务端周期同步的攻方抓持锚点快照（含受限速度外推）平滑跟随，同时保留与世界环境的真实碰撞。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosWallDragCarriedMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosWallDragCarriedMode(const FObjectInitializer& ObjectInitializer);

	/** 会话结束或超时后返回的常规运动模式。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag")
	FName ExitMovementMode = DefaultModeNames::Falling;

	/**
	 * 根据同一物理 Solver 中攻方的实时位姿计算本帧守方目标锚点与朝向，
	 * 自动消除同帧内攻守 Tick 先后顺序造成的 1 帧差。
	 */
	static UE_API void ComputeCoupledAnchorFromAttacker(
		const FVector& AttackerLocation,
		const FVector& AttackerVelocity,
		const FVector& AttackerDirection,
		bool bAttackerAlreadyTickedThisFrame,
		const FWallDragCarryParams& Params,
		float DeltaSeconds,
		FVector& OutAttackerEndLocation,
		FVector& OutAnchorLocation,
		float& OutTargetFacingYaw);

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/** 全局进入判定：同步状态出现活跃的 FWallDragCarrySyncState 时，按角色切入 Carry 或 Carried 模式。 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosWallDragCarryEnterCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosWallDragCarryEnterCheck(const FObjectInitializer& ObjectInitializer);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag")
	FName AttackerCarryModeName = UChaosWallDragCarryMode::ModeName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag")
	FName VictimCarriedModeName = UChaosWallDragCarriedMode::ModeName;

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	//~End UBaseMovementModeTransition Interface
};

#undef UE_API
