#pragma once

#include "ChaosMover/ChaosMovementModeTransition.h"
#include "ChaosMover/Character/Modes/ChaosFlyingMode.h"
#include "ChaosMover/Character/Modes/ChaosWalkingMode.h"
#include "CoreMinimal.h"
#include "PairedMovement/PairedMovementTypes.h"

#include "PairedMovementModes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class USharedChaosCharacterMovementSettings;

/**
 * 双人协同移动——主导方（A）地面推进模式：
 * 继承 UChaosWalkingMode，复用 UChaosCharacterWalkingExecutor（地面约束、坡面贴地、自动上下台阶）与 ModifyContacts；
 * 按 A 当前水平航向叠加 PlayerControlRatio（默认 0.2）类 Falling 控制权，并沿可站立地面切面推进。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedMoveGroundMode : public UChaosWalkingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosPairedMoveGroundMode(const FObjectInitializer& ObjectInitializer);

	/** 是否在斜坡上保持恒定水平速度投影（与 UChaosCharacterWalkingSource 一致）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement")
	bool bMaintainHorizontalGroundVelocity = true;

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 双人协同移动——主导方（A）空中无重力水平推进模式：
 * 继承 UChaosFlyingMode，复用 UChaosCharacterAirExecutor（自动抵消物理重力、保持直立）；
 * 按 A 当前水平航向叠加 PlayerControlRatio（默认 0.2）类 Falling 控制权进行无重力水平推进，
 * 同时持续更新地面扫描黑板以支持飞行中接触可站立地面时自动切回地面模式。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedMoveAirMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosPairedMoveAirMode(const FObjectInitializer& ObjectInitializer);

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 双人协同移动——主导方（A）贴墙拖行模式：
 * 继承 UChaosFlyingMode（移除 Mover_IsInAir / Mover_IsFlying 标签防 ABP 误切 Falling），
 * 每帧实时探测墙面法线以贴合弧面与平缓折角墙，维护主导方外法线 Stand-off 距离（使被推方贴墙不穿透且双方不重叠），
 * 并将主导方平地左右输入映射为墙面切平面内的斜向上/斜向下受控偏转。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedMoveWallMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosPairedMoveWallMode(const FObjectInitializer& ObjectInitializer);

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 双人协同交互——主导方（A）原地无重力锁位模式：
 * 继承 UChaosFlyingMode（移除 Mover_IsInAir / Mover_IsFlying 标签防 ABP 误切 Falling），
 * 播放单次或定格 CAS 期间使主导方原地零位移悬停（空中释放也不掉落），仅按角速度对齐目标前向并持续刷新脚下地面黑板。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedHoldMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosPairedHoldMode(const FObjectInitializer& ObjectInitializer);

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 双人协同移动——跟随方（B）物理耦合跟随模式：
 * 继承 UChaosFlyingMode，实时读取同 Solver 中主导方（A）的环形历史位姿并按 CAS 相对偏移与朝向平滑收敛，
 * 具备短距离防穿墙锚点钳制，完整保留与世界墙体和地面的物理碰撞。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedFollowMode : public UChaosFlyingMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit UChaosPairedFollowMode(const FObjectInitializer& ObjectInitializer);

	//~Begin UBaseMovementMode Interface
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
	//~End UBaseMovementMode Interface
};

/**
 * 全局进入转换：检测到活跃的 FPairedMovementSyncState 且当前未处于目标模式时，
 * 按角色配置的 GroundModeName / AirModeName 及当前接地状态自动切入。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedMovementEnterCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosPairedMovementEnterCheck(const FObjectInitializer& ObjectInitializer);

	/** 纯函数路由逻辑，便于在无完整物理 Solver 的单元测试中直接覆盖。 */
	static UE_API FName ResolveTargetModeName(const FPairedMovementSyncState& PairedState, FName CurrentModeName, bool bIsGrounded);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	//~End UBaseMovementModeTransition Interface
};

/**
 * 主导方地面转空中转换：地面扫描失去可行走支撑（或距地超出 MaxStepHeight）时切入 SyncState.AirModeName。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedGroundToAirCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosPairedGroundToAirCheck(const FObjectInitializer& ObjectInitializer);

	/** 悬空容忍宽限时间（秒），防止跨越极细地缝时瞬时抖动切空。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ForceUnits = "s"))
	float MaxUnsupportedTimeSeconds = 0.05f;

	/** 纯函数判定是否应由地面模式切入空中模式。 */
	static UE_API bool ShouldTransitionToAir(bool bHasWalkableFloor, float FloorDist, float ExpectedFloorDistance, float MaxStepHeight);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual void OnRegistered() override;
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	//~End UBaseMovementModeTransition Interface

private:
	TWeakObjectPtr<const USharedChaosCharacterMovementSettings> SharedSettingsWeakPtr;
};

/**
 * 主导方空中转地面转换：下方检测到可站立地面且在着陆容差（与 MaxStepHeight 形成防抖迟滞带）内时切入 SyncState.GroundModeName。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedAirToGroundCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosPairedAirToGroundCheck(const FObjectInitializer& ObjectInitializer);

	/** 空中水平贴近地面时触发切回地面模式的距离容差（cm，小于 MaxStepHeight 以避免地空边界震荡）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ForceUnits = "cm"))
	float LandingDistanceTolerance = 8.0f;

	/** 纯函数判定是否应由空中无重力模式切回地面贴地模式。 */
	static UE_API bool ShouldTransitionToGround(bool bHasWalkableFloor, float FloorDist, float ExpectedFloorDistance, float DistanceTolerance);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	//~End UBaseMovementModeTransition Interface
};

/**
 * 主导方自由推进转贴墙转换：挂于 PairedMoveGround 与 PairedMoveAir，
 * 前向球扫探测到竖直/陡墙且满足入射条件时，裁决左/右墙方位并同帧切入 SyncState.WallModeName。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedToWallCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosPairedToWallCheck(const FObjectInitializer& ObjectInitializer);

	/** 纯函数：校验当前同步状态是否允许执行撞墙吸附探测。 */
	static UE_API bool CanStartWallCheck(const FPairedMovementSyncState& PairedState);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;
	//~End UBaseMovementModeTransition Interface
};

/**
 * 主导方贴墙转自由推进转换：挂于 PairedMoveWall，
 * 遇到锐角死角内凹墙或连续失墙超过宽限帧时，同帧清除墙面状态（并写入防抖重入冷却）且按脚下接地状态切回 Ground 或 Air 模式。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedWallToFreeCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosPairedWallToFreeCheck(const FObjectInitializer& ObjectInitializer);

	/** 离墙时判定脚下可站立地面回落 GroundMode 的距离容差（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Wall", meta = (ClampMin = "0", ForceUnits = "cm"))
	float LandingDistanceTolerance = 12.0f;

	/** 纯函数：根据当前帧贴墙探测结果与连续失墙计数判定是否应离墙切回常规模式。 */
	static UE_API bool ShouldLeaveWall(bool bHasWallContact, bool bBlockedBySharpCorner, int32 CurrentLoseContactFrames, int32 GraceFrames);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;
	//~End UBaseMovementModeTransition Interface
};

/**
 * 配对模式通用退出转换：当 FPairedMovementSyncState 失效或过期时，按 ExitModeName 或当前接地状态切回常规模式。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType, EditInlineNew, DefaultToInstanced)
class UChaosPairedMovementExitCheck : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit UChaosPairedMovementExitCheck(const FObjectInitializer& ObjectInitializer);

	/** 纯函数解析退出目标模式名。 */
	static UE_API FName ResolveExitModeName(const FPairedMovementSyncState* PairedState, bool bHasWalkableFloor);

	//~Begin UBaseMovementModeTransition Interface
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void Trigger_Implementation(const FSimulationTickParams& Params) override;
	//~End UBaseMovementModeTransition Interface
};

#undef UE_API
