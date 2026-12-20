#pragma once

#include "Abilities/GameplayAbilityTargetTypes.h"
#include "CoreMinimal.h"
#include "InstantMovementEffect.h"
#include "MoverTypes.h"
#include "NativeGameplayTags.h"

#include "PairedMovementTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class UMoverComponent;
class UWorld;

/** 双人协同移动系统原生 GameplayTag 集合。 */
namespace PairedMovementTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_PairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_PairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement_Leader);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_PairedMovement_Follower);
}

/** 双人协同移动参与方角色。 */
UENUM(BlueprintType)
enum class EPairedMovementRole : uint8
{
	None,
	Leader,
	Follower
};

/**
 * 双人协同移动纯值物理参数，随控制效果复制进入同步状态，物理线程无须访问 UObject/DataAsset。
 */
USTRUCT(BlueprintType)
struct FPairedMovementMotionParams
{
	GENERATED_BODY()

	/** 主导方（A）沿当前航向的基础前进速率（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "50", ForceUnits = "cm/s"))
	float ForwardSpeed = 1200.0f;

	/** 主导方（A）玩家控制权比例（0~1），类比 Falling 模式的 AirControlPercentage。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ClampMax = "1"))
	float PlayerControlRatio = 0.2f;

	/** 受 PlayerControlRatio 缩放的水平操控加速度（cm/s^2），用于平滑弯折推进航向。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0", ForceUnits = "cm/s^2"))
	float ControlAcceleration = 5000.0f;

	/** 主导方胶囊朝向跟随移动航向转正的最大角速度（度/秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float MaxTurnRateDegPerSec = 720.0f;

	/** 是否允许玩家通过反向输入按 PlayerControlRatio 适度减速；关闭时仅消费横向输入，防止急停或倒退。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement")
	bool bAllowBackwardSlowdown = false;

	/** 开启反向减速时的最低前进速度比例（相对 ForwardSpeed）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (EditCondition = "bAllowBackwardSlowdown", ClampMin = "0.1", ClampMax = "1"))
	float MinForwardSpeedRatio = 0.7f;

	/** 协同移动最长持续时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float MaxDurationSeconds = 2.5f;

	/** 跟随方（B）相对主导方（A）局部坐标系（X 前、Y 右、Z 上）的锚点偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ForceUnits = "cm"))
	FVector FollowerRelativeOffset = FVector(76.0, -7.0, 0.0);

	/** 跟随方（B）相对主导方（A）前进方向的朝向偏角（度；180 表示面向主导方）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ForceUnits = "degrees"))
	float FollowerRelativeYawDegrees = 180.0f;

	/** 跟随方追踪目标锚点的最大收敛速度（cm/s，运行时自动保底不低于 ForwardSpeed * 1.6）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FollowerMaxTrackingSpeed = 4800.0f;

	/** 跟随方对齐目标朝向的最大转向角速度（度/秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|PairedMovement|Follower", meta = (ClampMin = "1", ForceUnits = "degrees/s"))
	float FollowerTurnRateDegPerSec = 1440.0f;

	UE_API void NetSerialize(FArchive& Ar);
	UE_API bool operator==(const FPairedMovementMotionParams& Other) const;
};

/**
 * 双人协同移动持久化同步状态：参与 ChaosMover 网络复制与回滚重模拟。
 * 通过可配置的 GroundModeName / AirModeName / ExitModeName 支持不同技能复用同一底座驱动任意自定义 MovementMode。
 */
USTRUCT(BlueprintType)
struct FPairedMovementSyncState : public FMoverDataStructBase
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	/** 最近一次被显式或自然结束的会话编号（不参与 ShouldReconcile，仅用于客户端精准区分正常退出与回滚瞬态缺帧）。 */
	UPROPERTY()
	uint64 LastEndedSessionId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	EPairedMovementRole Role = EPairedMovementRole::None;

	/** 本参与方接地时使用的 MovementMode 名称。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName GroundModeName = NAME_None;

	/** 本参与方悬空时使用的 MovementMode 名称。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName AirModeName = NAME_None;

	/** 协同结束后切换到的模式名称；为 NAME_None 时按落地状态自动回落 Walking / Falling。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FName ExitModeName = NAME_None;

	/** 全局同步的启动服务器物理帧号（ChaosMover 异步固定步长路径权威时间轴）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 StartServerFrame = INDEX_NONE;

	/** 全局同步的到期服务器物理帧号（优先于本地 BaseSimTimeMs 判定，确保多端确定性同帧超时且不因本地时钟差触发回滚）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	int32 ExpirationServerFrame = INDEX_NONE;

	/** 非异步单机/单测回退用的本地仿真起始时刻（ms），在 StartServerFrame 有效时不参与网络回滚比对。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	double StartSimTimeMs = 0.0;

	/** 非异步单机/单测回退用的本地仿真到期时刻（ms），在 ExpirationServerFrame 有效时不参与网络回滚比对。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	double ExpirationSimTimeMs = 0.0;

	/** 主导方当前水平前进单位方向（Z = 0），每物理步确定性演化并随状态回滚。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector TravelDirection = FVector::ForwardVector;

	/** 首帧尚无同 Solver 历史记录时，跟随方用于启动收敛的兜底目标锚点。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector FallbackAnchorLocation = FVector::ZeroVector;

	/** 首帧兜底目标速度（用于轻量外推）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FVector FallbackAnchorVelocity = FVector::ZeroVector;

	/** 首帧兜底朝向 Yaw（度）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	float FallbackFacingYaw = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|PairedMovement")
	FPairedMovementMotionParams Params;

	/** 按全局 ServerFrame（优先）或本地 SimTimeMs 判定该配对会话是否仍活跃。 */
	UE_API bool IsActiveAt(int32 CurrentServerFrame, double CurrentSimTimeMs) const;

	/** 按 FMoverTimeStep 判定该配对会话是否仍活跃。 */
	UE_API bool IsActive(const FMoverTimeStep& TimeStep) const;

	/** 判断两个同步状态是否属于同一活跃配对会话的互补角色（Leader 与 Follower）。 */
	static UE_API bool IsComplementaryPair(
		const FPairedMovementSyncState& First,
		const FPairedMovementSyncState& Second,
		int32 CurrentServerFrame,
		double CurrentSimTimeMs);

	static UE_API bool IsComplementaryPair(
		const FPairedMovementSyncState& First,
		const FPairedMovementSyncState& Second,
		const FMoverTimeStep& TimeStep);

	/** 清空配对会话状态。 */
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
struct TStructOpsTypeTraits<FPairedMovementSyncState> : public TStructOpsTypeTraitsBase2<FPairedMovementSyncState>
{
	enum
	{
		WithNetSerializer = true,
		WithCopy = true
	};
};

/** 服务端权威下发的双人协同移动启停控制效果。 */
USTRUCT()
struct FPairedMovementControlEffect : public FInstantMovementEffect
{
	GENERATED_BODY()

	UPROPERTY()
	uint64 SessionId = 0;

	UPROPERTY()
	EPairedMovementRole Role = EPairedMovementRole::None;

	UPROPERTY()
	bool bEndSession = false;

	UPROPERTY()
	FName GroundModeName = NAME_None;

	UPROPERTY()
	FName AirModeName = NAME_None;

	UPROPERTY()
	FName ExitModeName = NAME_None;

	UPROPERTY()
	FVector InitialDirection = FVector::ForwardVector;

	UPROPERTY()
	FVector InitialAnchorLocation = FVector::ZeroVector;

	UPROPERTY()
	FVector InitialAnchorVelocity = FVector::ZeroVector;

	UPROPERTY()
	float InitialFacingYaw = 0.0f;

	UPROPERTY()
	FPairedMovementMotionParams Params;

	//~Begin FInstantMovementEffect Interface
	UE_API virtual bool ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState) override;
	UE_API virtual bool ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState) override;
	UE_API virtual FInstantMovementEffect* Clone() const override;
	UE_API virtual void NetSerialize(FArchive& Ar) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual FString ToSimpleString() const override;
	//~End FInstantMovementEffect Interface
};

template <>
struct TStructOpsTypeTraits<FPairedMovementControlEffect> : public TStructOpsTypeTraitsBase2<FPairedMovementControlEffect>
{
	enum
	{
		WithCopy = true
	};
};

/** 客户端激活配对技能时随 GAS TargetData 上报的本地已 Finalize 服务端物理帧号。 */
USTRUCT()
struct FPairedMovementActivationTargetData : public FGameplayAbilityTargetData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 TargetServerFrame = INDEX_NONE;

	//~Begin FGameplayAbilityTargetData Interface
	UE_API bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

	virtual UScriptStruct* GetScriptStruct() const override
	{
		return FPairedMovementActivationTargetData::StaticStruct();
	}
	//~End FGameplayAbilityTargetData Interface
};

template <>
struct TStructOpsTypeTraits<FPairedMovementActivationTargetData> : public TStructOpsTypeTraitsBase2<FPairedMovementActivationTargetData>
{
	enum
	{
		WithNetSerializer = true
	};
};

/** 双人协同移动纯数学计算（确定性、无副作用，供物理线程与单元测试直接调用）。 */
namespace PairedMovementMath
{
	/**
	 * 基于当前水平前进方向、世界空间移动输入与 PlayerControlRatio（默认 0.2）计算本物理步的新水平航向与水平线速度。
	 * 无输入时保持原水平航向与 ForwardSpeed 直线推进；有输入时施加类 Falling 受控偏转。
	 */
	UE_API void ComputeControlledHorizontalStep(
		const FVector& CurrentDirection,
		const FVector& MoveInputWorld,
		const FPairedMovementMotionParams& Params,
		float DeltaSeconds,
		FVector& OutNextDirection,
		FVector& OutHorizontalVelocity);

	/**
	 * 按主导方（A）实时位姿与是否已在本帧完成 Tick 的补偿，计算跟随方（B）本帧期望锚点与朝向 Yaw。
	 */
	UE_API void ComputeFollowerAnchor(
		const FVector& LeaderLocation,
		const FVector& LeaderVelocity,
		const FVector& LeaderDirection,
		bool bLeaderAlreadyTickedThisFrame,
		const FPairedMovementMotionParams& Params,
		float DeltaSeconds,
		FVector& OutLeaderEndLocation,
		FVector& OutAnchorLocation,
		float& OutTargetFacingYaw);

	/** 计算将当前 Yaw 平滑转至目标 Yaw 所需的角速度（度/秒），带死区与最大角速度钳制。 */
	UE_API float ComputeYawRateDegrees(float CurrentYaw, float TargetYaw, float MaxTurnRateDegPerSec, float DeltaSeconds, float DeadzoneDegrees = 0.5f);

	/** 根据基础最小调度延迟与参与方 RTT，计算避免客户端错过目标物理帧的安全调度延迟（秒）。 */
	UE_API double ComputeSafeActionDelaySeconds(double BaseMinDelaySeconds, double MaxParticipantRttSeconds);
}

/** 双人协同移动的会话编号与 ChaosMover 同步帧调度工具。 */
namespace UE::PairedMovement
{
	/** 分配单调递增的非零配对会话编号。 */
	UE_API uint64 AllocateSessionId();

	/** 计算双端可在同一服务器物理帧同步生效的物理帧号与固定步长（毫秒）。 */
	UE_API bool ComputeSynchronizedStartFrame(UWorld* World, const AActor* Leader, const AActor* Follower, int32& OutServerFrame, double& OutStepMs);

	/** 通过 ChaosMover Authority sim action（联网）或本地仿真队列（单机）提交启停控制效果。 */
	UE_API bool SubmitControlEffect(UMoverComponent& Mover, const FPairedMovementControlEffect& Effect, int32 TargetServerFrame = INDEX_NONE);
}

#undef UE_API
