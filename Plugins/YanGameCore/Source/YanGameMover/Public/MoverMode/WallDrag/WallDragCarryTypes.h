#pragma once

#include "CoreMinimal.h"
#include "InstantMovementEffect.h"
#include "MoverTypes.h"
#include "NativeGameplayTags.h"

#include "WallDragCarryTypes.generated.h"

#define UE_API YANGAMEMOVER_API

class AActor;
class UMoverComponent;
class UWorld;

/** 按墙摩擦抓持飞行状态标签，由 Carry/Carried 运动模式对外暴露。 */
YANGAMEMOVER_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_IsWallDragCarrying);

/** 抓持飞行参与方角色。 */
UENUM(BlueprintType)
enum class EWallDragCarryRole : uint8
{
	None,
	Attacker,
	Victim
};

/**
 * 配对胶囊接触禁用状态：写入同步状态后参与网络复制与回滚。
 * 同一非零 SessionId 的攻守双方在 Chaos OnModifyContacts 阶段禁用彼此胶囊碰撞，
 * 同时完整保留双方与世界墙体、地面及第三方角色之间的物理碰撞。
 */
USTRUCT(BlueprintType)
struct FWallDragPairContactState : public FMoverDataStructBase
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bIsAttacker = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bHasRole = false;

	/** 判断两个同步状态是否属于同一活跃配对会话并应禁用彼此胶囊接触。 */
	static UE_API bool ShouldDisableContact(const FWallDragPairContactState& First, const FWallDragPairContactState& Second);

	bool IsValid() const { return SessionId != 0; }
	void Clear()
	{
		SessionId = 0;
		bIsAttacker = false;
		bHasRole = false;
	}

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FWallDragPairContactState> : public TStructOpsTypeTraitsBase2<FWallDragPairContactState>
{
	enum
	{
		WithNetSerializer = true,
		WithCopy = true
	};
};

/** 在物理仿真同步状态中设置或清除配对接触禁用的即时移动效果。 */
USTRUCT()
struct FWallDragPairContactEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY()
	bool bIsAttacker = false;

	UPROPERTY()
	bool bHasRole = false;

	UPROPERTY()
	bool bClear = false;

	//~Begin FInstantMovementEffect Interface
	UE_API virtual bool ApplyMovementEffect(FApplyMovementEffectParams& Params, FMoverSyncState& OutputState) override;
	UE_API virtual bool ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	//~End FInstantMovementEffect Interface
};

template <>
struct TStructOpsTypeTraits<FWallDragPairContactEffect> : public TStructOpsTypeTraitsBase2<FWallDragPairContactEffect>
{
	enum
	{
		WithCopy = true
	};
};

/** 抓持飞行阶段的纯值参数，随控制效果复制进入同步状态，物理线程无须访问 DataAsset。 */
USTRUCT(BlueprintType)
struct FWallDragCarryParams
{
	GENERATED_BODY()

	/** 攻方抓持飞行前冲速率（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float CarrySpeed = 1400.0f;

	/** 抓持飞行期间附加的微弱重力系数（0 为纯水平无重力飞行）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0", ClampMax = "2"))
	float CarryGravityScale = 0.15f;

	/** 类下落受限空控比例（0~1），缩放横向移动输入对转向角速度的影响。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0", ClampMax = "1"))
	float CarryAirControlRatio = 0.45f;

	/** 攻方抓持飞行最大转向角速度（度/秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float MaxCarryTurnRateDegPerSec = 140.0f;

	/** 相对初始飞行朝向允许累计偏转的最大水平角度（度，正负对称）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0", ClampMax = "175", ForceUnits = "degrees"))
	float MaxTotalSteerAngleDegrees = 60.0f;

	/** 抓持飞行允许的最大俯仰角（度，正负对称），避免翻转或垂直冲天。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0", ClampMax = "80", ForceUnits = "degrees"))
	float MaxPitchDegrees = 35.0f;

	/** 抓持飞行最长持续时长（秒），超时未撞面由权威端转入直接甩飞。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float MaxCarryDurationSeconds = 1.8f;

	/** 守方追踪抓持锚点的最大收敛速度（cm/s，运行时保底不低于 CarrySpeed * 1.6 以防攻方反超守方）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float VictimFollowMaxSpeed = 4800.0f;

	/** 守方被扳正朝向的最大转向角速度（度/秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float VictimTurnRateDegrees = 720.0f;

	/** 守方使用旧攻方轨迹快照进行速度外推的最长允许时间（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "0", ClampMax = "0.8", ForceUnits = "s"))
	float SnapshotExtrapolationMaxSeconds = 0.35f;

	/** 物理线程同 Solver 实时耦合时守方相对攻方的前向偏移（cm，与 CAS_WallDrag_DragStart 对齐）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ClampMin = "20", ForceUnits = "cm"))
	float VictimForwardOffset = 76.0f;

	/** 物理线程同 Solver 实时耦合时守方相对攻方的横向偏移（cm；左负右正）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ForceUnits = "cm"))
	float VictimLateralOffset = -7.0f;

	/** 物理线程同 Solver 实时耦合时守方相对攻方的竖直偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ForceUnits = "cm"))
	float VictimVerticalOffset = 0.0f;

	/** 物理线程同 Solver 实时耦合时守方相对攻方前进方向的朝向偏角（度；180 表示面向攻方）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Carry", meta = (ForceUnits = "degrees"))
	float VictimYawOffsetFromDirection = 180.0f;

	UE_API void NetSerialize(FArchive& Ar);
	UE_API bool operator==(const FWallDragCarryParams& Other) const;
};

/** 抓持飞行同步状态：参与 ChaosMover 复制与回滚，攻守双方共用同一结构体并按 Role 分支求值。 */
USTRUCT(BlueprintType)
struct FWallDragCarrySyncState : public FMoverDataStructBase
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	EWallDragCarryRole Role = EWallDragCarryRole::None;

	UPROPERTY()
	uint32 UpdateSequence = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	int32 StartFrame = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	double StartSimTimeMs = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	double ExpirationSimTimeMs = 0.0;

	/** 攻方初始发射方向（单位向量），作为 MaxTotalSteerAngleDegrees 钳制基准。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector InitialDirection = FVector::ForwardVector;

	/** 攻方当前受控航向（单位向量），每个物理步确定性演进并随同步状态回滚。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector CurrentDirection = FVector::ForwardVector;

	/** 守方期望被抓持的目标位置快照（世界空间）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector TargetAnchorLocation = FVector::ZeroVector;

	/** 守方抓持目标速度快照（世界空间），供快照间隔内平滑外推。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector TargetAnchorVelocity = FVector::ZeroVector;

	/** 守方快照写入时的仿真时间戳（毫秒）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	double SnapshotSimTimeMs = 0.0;

	/** 守方目标朝向 Yaw（度）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	float TargetFacingYaw = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FWallDragCarryParams Params;

	/** 当前仿真时刻该抓持飞行会话是否仍然活跃。 */
	UE_API bool IsActive(double CurrentSimTimeMs) const;

	/** 按受限外推窗口计算当前时刻守方应追踪的世界锚点位置。 */
	UE_API FVector ComputeExtrapolatedAnchor(double CurrentSimTimeMs) const;

	/** 清空抓持飞行状态并退出模式。 */
	UE_API void Clear();

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FWallDragCarrySyncState> : public TStructOpsTypeTraitsBase2<FWallDragCarrySyncState>
{
	enum
	{
		WithNetSerializer = true,
		WithCopy = true
	};
};

/** 服务端权威下发的抓持飞行控制效果：负责启动、刷新守方锚点快照与终止会话。 */
USTRUCT()
struct FWallDragCarryControlEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY()
	EWallDragCarryRole Role = EWallDragCarryRole::None;

	UPROPERTY()
	uint32 UpdateSequence = 0;

	UPROPERTY()
	bool bEndSession = false;

	/** 结束会话时是否一并清除配对接触禁用；切换至 WallGrind 时可置 false 避免接触空窗。 */
	UPROPERTY()
	bool bClearPairContactOnEnd = true;

	UPROPERTY()
	int32 StartFrame = INDEX_NONE;

	UPROPERTY()
	FVector InitialDirection = FVector::ForwardVector;

	UPROPERTY()
	FVector TargetAnchorLocation = FVector::ZeroVector;

	UPROPERTY()
	FVector TargetAnchorVelocity = FVector::ZeroVector;

	UPROPERTY()
	float TargetFacingYaw = 0.0f;

	UPROPERTY()
	FWallDragCarryParams Params;

	//~Begin FInstantMovementEffect Interface
	UE_API virtual bool ApplyMovementEffect(FApplyMovementEffectParams& Params, FMoverSyncState& OutputState) override;
	UE_API virtual bool ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual FString ToSimpleString() const override;
	//~End FInstantMovementEffect Interface
};

template <>
struct TStructOpsTypeTraits<FWallDragCarryControlEffect> : public TStructOpsTypeTraitsBase2<FWallDragCarryControlEffect>
{
	enum
	{
		WithCopy = true
	};
};

namespace UE::YanMover::WallDrag
{
	/** 计算攻守双端可在同一物理帧同步生效的服务器物理帧号与固定步长（毫秒）。 */
	UE_API bool ComputeSynchronizedStartFrame(UWorld* World, const AActor* Attacker, const AActor* Victim, int32& OutServerFrame, double& OutStepMs);

	/** 通过 Authority sim action（联网）或本地仿真队列（单机）下发抓持飞行控制效果。 */
	UE_API bool SubmitCarryControlEffect(UMoverComponent& Mover, const FWallDragCarryControlEffect& Effect, int32 TargetServerFrame = INDEX_NONE);

	/** 通过 Authority sim action（联网）或本地仿真队列（单机）下发配对胶囊接触控制效果。 */
	UE_API bool SubmitPairContactEffect(UMoverComponent& Mover, const FWallDragPairContactEffect& Effect, int32 TargetServerFrame = INDEX_NONE, float ExtraDelaySeconds = 0.0f);
}

#undef UE_API
