#pragma once

#include "CoreMinimal.h"
#include "InstantMovementEffect.h"
#include "LayeredMove.h"
#include "LayeredMoveBase.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "NativeGameplayTags.h"

#include "YanWallGrindMove.generated.h"

#define UE_API YANGAMEMOVER_API

/** 贴墙推进状态标签，由本效果在存续期间对外暴露 */
YANGAMEMOVER_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_IsWallGrinding);

/**
 * 贴墙与 3D 按面摩擦推进：把角色送上一条贴合墙面/斜墙/地面的折线，沿折线匀减速滑行至速度耗尽、走完全程或到达时长上限。
 *
 * 推进双方各自持有一份本效果，靠参数区分角色：双方按同一确定性方程与同一条折线各自求值，
 * 相对位置因而在延迟与回滚下严格守恒。支持旧版 2D `Path` 与新版 3D 表面标架 `SurfacePath`。
 *
 * 路径由服务器一次算定，与同一会话编号、开始帧及绝对起滑时间一并下发，不随墙体移动。
 *
 * 阶段划分：
 *  - 缓动段：自各自的 StartSimTimeMs 起 PullDurationMs 内，从 StartLocation 走向折线起点；
 *  - 悬停段：缓动结束至 GrindStartSimTimeMs，锁在折线起点等待对侧同步起滑；
 *  - 推进段：自 GrindStartSimTimeMs 起按 s(t) = s0·t − ½·a·t² 求弧长，
 *    位置由弧长在折线上求值，速度由位置差反推，被阻挡时自然收敛而不会积攒动能。
 */
USTRUCT(BlueprintType)
struct FYanLayeredMove_WallGrind : public FLayeredMoveBase
{
	GENERATED_BODY()

	UE_API FYanLayeredMove_WallGrind();

	virtual ~FYanLayeredMove_WallGrind() = default;

	/** 兼容旧版 2D 贴墙的路径折线（世界空间，至少两点）。当 SurfacePath 非空时优先使用 SurfacePath。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	TArray<FVector> Path;

	/** 3D 表面标架路径折线（世界空间位置 + 局部表面外法线，至少两点），支持斜墙、不平整立面与地面起伏。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	TArray<FWallDragSurfacePoint> SurfacePath;

	/** 表面分类（Wall / Ground / Ceiling），供业务层与表现层读取。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	ESurfaceDragType SurfaceType = ESurfaceDragType::Wall;

	/** 缓动起点（世界空间），取发起帧的仿真位置 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	FVector StartLocation = FVector::ZeroVector;

	/**
	 * 路径坐标系下的常量偏移：
	 *  - 旧版 2D Path：X 沿切线、Y 沿水平外向、Z 沿世界上；
	 *  - 新版 3D SurfacePath：X 沿 3D 切线 T、Y 沿正交化表面外法线 N_perp、Z 沿侧向轴 B = N_perp × T。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	FVector PathFrameOffset = FVector::ZeroVector;

	/** 双方共同的起滑时刻（绝对仿真时间，毫秒），须取自同一来源 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	double GrindStartSimTimeMs = 0.0;

	/** 沿面初速（cm/s），由发起帧的速度在表面切线上的投影取定 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float EntrySpeed = 0.f;

	/** 摩擦减速度（cm/s²）。与初速一同决定推进距离 s0²/(2a) 与时长 s0/a */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0"))
	float Deceleration = 900.f;

	/** 摩擦推进段的最大时长硬上限（秒）；小于等于 0 表示不额外截断，完全按速度耗尽或折线终点收尾。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0", ForceUnits = "s"))
	float MaxGrindDurationSeconds = 0.f;

	/** 缓动段时长（毫秒），决定贴上折线的快慢。无须位移时取 0 即可跳过缓动 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0", ForceUnits = "ms"))
	float PullDurationMs = 80.f;

	/** 缓动段的时间重映射指数：小于 1 起步快、末端收得缓 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0.01"))
	float EaseExponent = 0.5f;

	/** 悬停段回正的速度上限（cm/s），防止被外力推开后以过大速度弹回 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxHoldSpeed = 600.f;

	/** 缓动段与推进段限速：被阻挡而落后于期望位置时，不允许本步速度超过理论值 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	bool bRestrictSpeedToExpected = true;

	/** 是否接管朝向（攻守均可按需开启）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	bool bControlOrientation = false;

	/** 接管朝向时相对路径切线的水平偏角（度）：0 为面朝推进方向，±90 为面向/背向墙面 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ForceUnits = "degrees"))
	float YawOffsetFromTangent = 0.f;

	/** 接管朝向时的转向速率上限（度/秒），避免瞬间扭头 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover, meta = (ClampMin = "1"))
	float TurnRateDegrees = 720.f;

	/**
	 * 被推方专用：凭 FYanCharacterInputs::bWantsToBreakFree 提前结束。
	 * 与发起方分用不同的输入位，否则双方的技能同帧写同一字段时会互相覆盖。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	bool bCanBreakFree = false;

	/** 被推方获准挣脱的最早绝对仿真时刻（毫秒），早于此时刻忽略挣脱输入 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	double BreakFreeUnlockSimTimeMs = 0.0;

	/**
	 * 发起方专用：推进意图 FYanCharacterInputs::bWantsToWallGrind 落回 false 即结束。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Mover)
	bool bEndOnGrindIntentCleared = false;

	/** 服务端会话编号；零仅用于不经会话的既有移动。 */
	UPROPERTY()
	uint64 SessionId = 0;

	/** 当前移动是否属于攻方角色，用于 OnModifyContacts 配对胶囊接触校验。 */
	UPROPERTY()
	bool bIsAttacker = false;

	UPROPERTY()
	bool bSessionEnded = false;

	/** 网络物理时间以固定步长和 ServerFrame 计算；各机器的本地求解器时钟可以偏移。 */
	UPROPERTY()
	double ServerStepMs = 0.0;

	UPROPERTY()
	int32 StartFrame = INDEX_NONE;

	UPROPERTY()
	double ScheduledStartSimTimeMs = 0.0;

	UPROPERTY()
	FName PreferredGrindMode;

	/** 是否使用 3D 表面标架路径。 */
	bool UsesSurfacePath() const { return SurfacePath.Num() >= 2; }

	/** 折线总弧长（cm），自动区分 3D SurfacePath 与 2D Path。 */
	UE_API double ComputePathTotalLength() const;

	/** 推进段有效持续时长（秒），已计入 MaxGrindDurationSeconds 硬上限。 */
	UE_API double ComputeEffectiveDurationSeconds() const;

	/** 在给定起滑后耗时（秒）求值表面中心位置、单位切线、外法线与累计行进距离。 */
	UE_API bool EvaluateSurfacePoseAtElapsed(double GrindElapsedSeconds, FVector& OutPathLocation, FVector& OutTangent, FVector& OutSurfaceNormal, double& OutTraveledDistance) const;

	//~Begin FLayeredMoveBase Interface
	virtual bool SupportsAsync() const override { return true; }

	UE_API virtual bool HasGameplayTag(FGameplayTag TagToFind, bool bExactMatch) const override;
	UE_API virtual void GetGameplayTags(FGameplayTagContainer& InOutTags) const override;

	UE_API virtual bool GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove) override;
	UE_API virtual bool GenerateMove_Async(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove) override;

	UE_API virtual bool IsFinished(double CurrentSimTimeMs) const override;
	UE_API virtual FLayeredMoveBase* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual FString ToSimpleString() const override;
	UE_API virtual void AddReferencedObjects(class FReferenceCollector& Collector) override;
	//~End FLayeredMoveBase Interface

private:
	// 把线性进度重映射为位移进度，两端须得到完全一致的结果，故只用纯函数
	UE_API float ApplyTimeMapping(float LinearFraction) const;

	// 弧长处的落位点：折线上的位置加上路径/表面标架偏移；一并给出切线与表面法线
	UE_API FVector ComputeTargetLocation(double Distance, FVector& OutTangent, FVector& OutSurfaceNormal) const;

	// 由「上一步期望位置 → 本步期望位置」反推速度，落后于期望位置时不允许超过理论速度
	UE_API FVector ComputeTrackingVelocity(const FVector& DesiredLocation, const FVector& PreviousDesiredLocation, const FVector& CurrentLocation, float DeltaSeconds) const;

	// 悬停段：一律收敛回折线起点，受 MaxHoldSpeed 限制
	UE_API FVector ComputeHoldVelocity(const FVector& DesiredLocation, const FVector& CurrentLocation, float DeltaSeconds) const;

	// 按切线（水平退化时回退至法线）加偏角求本帧角速度（度/秒），受 TurnRateDegrees 限制
	UE_API FVector ComputeAngularVelocity(const FRotator& CurrentOrientation, const FVector& Tangent, const FVector& SurfaceNormal, float DeltaSeconds) const;
};

template <>
struct TStructOpsTypeTraits<FYanLayeredMove_WallGrind> : public TStructOpsTypeTraitsBase2<FYanLayeredMove_WallGrind>
{
	enum
	{
		WithCopy = true
	};
};

/** 在裁决帧终止匹配会话的排队及活跃移动。 */
USTRUCT()
struct FWallGrindEndEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	//~Begin FInstantMovementEffect Interface
	UE_API virtual bool ApplyMovementEffect(FApplyMovementEffectParams& Params, FMoverSyncState& OutputState) override;
	UE_API virtual bool ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	//~End FInstantMovementEffect Interface
};

template <>
struct TStructOpsTypeTraits<FWallGrindEndEffect> : public TStructOpsTypeTraitsBase2<FWallGrindEndEffect>
{
	enum { WithCopy = true };
};

#undef UE_API
