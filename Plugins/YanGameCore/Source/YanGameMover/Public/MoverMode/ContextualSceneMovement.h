#pragma once

#include "ChaosMover/Character/Modes/ChaosCharacterMovementMode.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "MoverEffect/YanTeleportEffect.h"
#include "MoverTypes.h"
#include "ContextualSceneMovement.generated.h"

#define UE_API YANGAMEMOVER_API

class AActor;
class UAnimMontage;
class UMoverComponent;

/** 本地输入历史中的预测请求，网络序列化时不发送预测位姿。 */
USTRUCT()
struct FContextualScenePrediction : public FMoverDataStructBase
{
	GENERATED_BODY()

	FVector  Location  = FVector::ZeroVector;
	FRotator Rotation  = FRotator::ZeroRotator;
	FName    ModeName  = NAME_None;
	uint32   RequestId = 0;
	bool     bAbort    = false;

	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void                  Merge(const FMoverDataStructBase& From) override;
};

template <>
struct TStructOpsTypeTraits<FContextualScenePrediction> : TStructOpsTypeTraitsBase2<FContextualScenePrediction>
{
	enum { WithNetSerializer = true };
};

/** 参与 Mover 回滚的场景状态。 */
USTRUCT()
struct FContextualSceneMovementState : public FMoverDataStructBase
{
	GENERATED_BODY()

	uint32   PredictionId    = 0;
	uint32   SceneId         = 0;
	double   ReleaseTimeMs   = 0;
	FName    ModeName        = NAME_None;
	FVector  AlignedLocation = FVector::ZeroVector;
	FRotator AlignedRotation = FRotator::ZeroRotator;

	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API static bool                   IsLocked(const FMoverSyncState& State, double TimeMs);
	UE_API static FName                  GetEffectiveModeName(FName InModeName);
	UE_API static bool                   IsInSceneMode(const FMoverSyncState& State);
};

template <>
struct TStructOpsTypeTraits<FContextualSceneMovementState> : TStructOpsTypeTraitsBase2<FContextualSceneMovementState>
{
	enum { WithNetSerializer = true };
};

/** 瞬移、重置速度并锁定运动，DurationMs 为零时释放指定场景。 */
USTRUCT()
struct FContextualSceneAlignmentEffect : public FYanTeleportEffect
{
	GENERATED_BODY()

	FContextualSceneAlignmentEffect()
	{
		bUseActorRotation              = false;
		bOverrideVelocityAfterTeleport = true;
	}

	UPROPERTY()
	uint32 RequestId = 0;

	UPROPERTY()
	float DurationMs = 0;

	UPROPERTY()
	FName ModeName = NAME_None;

	bool bPrediction = false;

	UE_API virtual bool                    ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void                    NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct*          GetScriptStruct() const override;
};

/** 只提供 CAS Root Motion 的物理解算，无主动移动量。 */
UCLASS(MinimalAPI)
class UContextualSceneMovementMode : public UChaosCharacterMovementMode
{
	GENERATED_BODY()

public:
	static UE_API const FName ModeName;

	UE_API explicit     UContextualSceneMovementMode(const FObjectInitializer& ObjectInitializer);
	UE_API virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	UE_API virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;
};

/** 在本地预测仿真内提交瞬移，或根据权威状态进入场景模式。 */
UCLASS(MinimalAPI)
class UContextualSceneEnterTransition : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit                      UContextualSceneEnterTransition(const FObjectInitializer& ObjectInitializer);
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void                  Trigger_Implementation(const FSimulationTickParams& Params) override;
};

/** 收到场景结束或到达兜底时限后恢复常规落地判定。 */
UCLASS(MinimalAPI)
class UContextualSceneExitTransition : public UChaosMovementModeTransition
{
	GENERATED_BODY()

public:
	UE_API explicit                      UContextualSceneExitTransition(const FObjectInitializer& ObjectInitializer);
	UE_API virtual FTransitionEvalResult Evaluate_Implementation(const FSimulationTickParams& Params) const override;
	UE_API virtual void                  Trigger_Implementation(const FSimulationTickParams& Params) override;
};

namespace UE::YanMover::ContextualScene
{
	/** 获取联网下 Authority sim action 的调度延迟（Standalone 返回 0）。 */
	UE_API float GetEventSchedulingDelaySeconds(const AActor* Owner);

	/** 通过 ChaosMover Authority sim action 或单机队列提交场景对齐/释放效果。 */
	UE_API bool SubmitAlignmentEffect(UMoverComponent& Mover, const FContextualSceneAlignmentEffect& Effect, float DelaySeconds = 0.f);

	/** 检查 Mover 仿真同步状态是否已确认落位到指定 SceneId 并处于场景模式。 */
	UE_API bool IsAlignedToScene(const UMoverComponent* Mover, uint32 SceneId);

	/** 提交异步仿真驱动的蒙太奇 RootMotion LayeredMove。 */
	UE_API bool QueueSimDrivenAnimRootMotion(UMoverComponent& Mover, UAnimMontage& AnimMontage, float StartingMontagePosition, float& OutDelaySeconds, bool& bOutUsesSimDriven);
}

#undef UE_API
