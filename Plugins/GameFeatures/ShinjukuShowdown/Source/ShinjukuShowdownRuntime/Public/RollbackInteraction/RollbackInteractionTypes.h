#pragma once

#include "Containers/ArrayView.h"
#include "CoreMinimal.h"
#include "MoverTypes.h"
#include "NativeGameplayTags.h"
#include "PairedMovement/PairedMovementTypes.h"

#include "RollbackInteractionTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 通用多人回滚交互系统原生 GameplayTag 集合。 */
namespace RollbackInteractionTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_RollbackThrow);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_RollbackPairedMovement);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Mover_ShinjukuShowdown_RollbackThrow);
}

/** 回滚交互动作样式：普通投技（含拆投窗口）或双人协同推进（桥接 PairedMovement 物理模式）。 */
UENUM(BlueprintType)
enum class ERollbackInteractionStyle : uint8
{
	Throw,
	PairedCarry
};

/** 通用多人回滚交互状态机阶段（所有阶段均在固定物理步确定性演化并随同步状态回滚）。 */
UENUM(BlueprintType)
enum class ERollbackInteractionPhase : uint8
{
	Idle,
	Startup,
	Active,
	Holding,
	Throwing,
	PairedActive,
	PairedFinish,
	Recovery,
	WhiffRecovery,
	TechRecovery
};

/** 单帧局部根运动采样点（相对发起方 t=0 局部坐标架：X前、Y右、Z上）。 */
struct FRollbackTrajectorySample
{
	FVector Location = FVector::ZeroVector;
	float YawDegrees = 0.0f;
};

/**
 * 从只读 CAS 资产烘焙的双人确定性根运动轨迹（不可变共享数据，物理线程无锁只读）：
 * 按固定采样间隔存储 Primary（发起方）与 Secondary（受投方）在发起方 t=0 局部坐标架中的 Actor 位姿，
 * 在任意物理帧 O(1) 线性插值采样，严格与表现层按帧蒙太奇时间同源且完全可回滚。
 */
struct FRollbackInteractionTrajectory
{
	float SampleIntervalSeconds = 1.0f / 60.0f;
	float DurationSeconds = 0.0f;
	TArray<FRollbackTrajectorySample> LeaderSamples;
	TArray<FRollbackTrajectorySample> FollowerSamples;

	bool IsValid() const
	{
		return SampleIntervalSeconds > UE_SMALL_NUMBER
			&& !LeaderSamples.IsEmpty()
			&& LeaderSamples.Num() == FollowerSamples.Num();
	}

	/** 按动画秒数采样双方在发起方 t=0 局部坐标架中的位置与偏航角。 */
	UE_API bool SampleAtTime(
		float TimeSeconds,
		FVector& OutLeaderLocalLocation,
		float& OutLeaderLocalYawDegrees,
		FVector& OutFollowerLocalLocation,
		float& OutFollowerLocalYawDegrees) const;
};

/**
 * 单个回滚交互动作的纯值物理与帧数据规则（物理线程零 UObject 访问）。
 * 由 URollbackInteractionComponent 在游戏线程初始化并按需从只读 CAS 资产推导偏移、时长与根运动轨迹后写入。
 */
USTRUCT(BlueprintType)
struct FRollbackInteractionActionRule
{
	GENERATED_BODY()

	/** 交互样式：Throw（格斗投技+拆投）或 PairedCarry（双人推进/贴墙/终结）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction")
	ERollbackInteractionStyle Style = ERollbackInteractionStyle::Throw;

	/** 起手前摇物理帧数（60Hz 下 5 帧 ≈ 83ms，可自然吸收 C/S 单程延迟）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "1", ClampMax = "120"))
	int32 StartupFrames = 5;

	/** 有效抓取判定窗口物理帧数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "1", ClampMax = "120"))
	int32 ActiveFrames = 3;

	/** 拆投窗口物理帧数（Throw 样式有效；设为 0 表示跳过 Holding 直接进入 Throwing）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "0", ClampMax = "120"))
	int32 TechFrames = 9;

	/** 投出演出物理帧数（Throw 样式有效；可由只读 CAS 资产有效时长自动换算覆盖）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "1", ClampMax = "600"))
	int32 ExecuteFrames = 60;

	/** 投出完成后恢复硬直物理帧数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "0", ClampMax = "240"))
	int32 RecoveryFrames = 12;

	/** 抓空后硬直物理帧数（PairedCarry 可设为 0 或极短帧数以保持连贯）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "0", ClampMax = "240"))
	int32 WhiffRecoveryFrames = 20;

	/** 拆投弹开后恢复硬直物理帧数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Frames", meta = (ClampMin = "1", ClampMax = "240"))
	int32 TechRecoveryFrames = 18;

	/** 发起方是否必须处于地面才可启动。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Targeting")
	bool bRequireGroundedAttacker = true;

	/** 目标是否必须处于地面才可被抓取。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Targeting")
	bool bRequireGroundedVictim = true;

	/** 该动作是否支持同帧互拆与拆投窗口解投。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Rules")
	bool bCanBeTeched = true;

	/** 松开对应输入键时是否触发 PairedCarry 结束或进入贴墙终结。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Rules")
	bool bEndOnInputRelease = false;

	/** 起手/有效判定阶段是否允许发起方保持自由移动（Throw 默认锁定原地起手，PairedCarry 默认允许跑动中无缝起手）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Rules")
	bool bAllowMovementDuringStartup = false;

	/** PairedCarry 主导方是否原地无重力锁位（用于原地特写交互技能）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Rules")
	bool bLeaderStationary = false;

	/** 角色中心最大水平抓取距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Targeting", meta = (ClampMin = "10", ForceUnits = "cm"))
	float Range = 220.0f;

	/** 允许的最大竖直高度差（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Targeting", meta = (ClampMin = "0", ForceUnits = "cm"))
	float MaxHeightDifference = 90.0f;

	/** 前方抓取扇区半角（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Targeting", meta = (ClampMin = "1", ClampMax = "180", ForceUnits = "degrees"))
	float HalfAngleDegrees = 65.0f;

	/** Throw 样式下受害者相对发起方局部坐标系（X 前、Y 右、Z 上）的贴合锚点偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw", meta = (ForceUnits = "cm"))
	FVector ThrowRelativeOffset = FVector(100.0, 0.0, 0.0);

	/** Throw 样式下受害者相对发起方朝向的偏角（度，180 表示面对面）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw", meta = (ForceUnits = "degrees"))
	float ThrowRelativeYawDegrees = 180.0f;

	/** Throw 样式下是否按只读 CAS 资产烘焙的双人 RootMotion 轨迹驱动胶囊体位移与朝向（避免动画脚底滑步）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw")
	bool bUseSceneRootMotionTrajectory = true;

	/** Throw 样式的 Throwing 阶段是否使用抛物线位移弧线（仅在未启用 CAS 根运动轨迹时生效）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw")
	bool bUseThrowArc = false;

	/** 开启抛物线位移弧线时的投出水平终点距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw", meta = (EditCondition = "bUseThrowArc", ClampMin = "1", ForceUnits = "cm"))
	float ThrowDistance = 260.0f;

	/** 开启抛物线位移弧线时的投出最高抬升高度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw", meta = (EditCondition = "bUseThrowArc", ClampMin = "0", ForceUnits = "cm"))
	float ThrowHeight = 100.0f;

	/** 拆投成功时双方沿背向弹开的距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Throw", meta = (ClampMin = "0", ForceUnits = "cm"))
	float TechPushbackDistance = 70.0f;

	/** PairedCarry 主导方地面模式名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|PairedCarry")
	FName LeaderGroundModeName = TEXT("PairedMoveGround");

	/** PairedCarry 主导方空中模式名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|PairedCarry")
	FName LeaderAirModeName = TEXT("PairedMoveAir");

	/** PairedCarry 主导方贴墙模式名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|PairedCarry")
	FName LeaderWallModeName = TEXT("PairedMoveWall");

	/** PairedCarry 跟随方模式名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|PairedCarry")
	FName FollowerModeName = TEXT("PairedFollow");

	/** PairedCarry 退出目标模式名（NAME_None 表示按接地自动回落 Walking / Falling）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|PairedCarry")
	FName ExitModeName = NAME_None;

	/** PairedCarry 物理推进、贴墙拖行与退出甩飞纯值参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|PairedCarry")
	FPairedMovementMotionParams PairedMotionParams;

	/** 运行时从只读 CAS 资产烘焙的不可变双人根运动轨迹（共享只读指针，PT 零拷贝且零 UObject 访问）。 */
	TSharedPtr<const FRollbackInteractionTrajectory> RootMotionTrajectory;

	/** 校验配置有效性，防止非法零帧或 NaN 参数污染确定性仿真。 */
	UE_API bool IsValid() const;
};

/**
 * 随 FMoverInputCmdContext 上传的极简纯输入指令：
 * 仅携带按键单调序号、触发槽位与当前持续按住掩码，零服务端验证 RPC。
 */
USTRUCT()
struct FRollbackInteractionInputs : public FMoverDataStructBase
{
	GENERATED_BODY()

	/** 单调递增按下序号（0 保留为空输入）；丢包重传或外推不会重复发起交互。 */
	UPROPERTY()
	uint32 PressSequence = 0;

	/** 本次按键对应的交互动作槽位索引。 */
	UPROPERTY()
	uint8 ActionSlot = 0;

	/** 当前持续按住的动作槽位位掩码（bit i 表示槽位 i 处于按住态）。 */
	UPROPERTY()
	uint8 HoldMask = 0;

	/** 查询指定槽位当前是否处于按住状态。 */
	bool IsActionHeld(const uint8 Slot) const
	{
		return Slot < 8 && (HoldMask & static_cast<uint8>(1u << Slot)) != 0;
	}

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void Merge(const FMoverDataStructBase& From) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FRollbackInteractionInputs> : public TStructOpsTypeTraitsBase2<FRollbackInteractionInputs>
{
	enum { WithNetSerializer = true };
};

/** 一次确定性完成的交互结算事件（随同步状态历史回滚与恢复，不携带游戏线程 UObject 引用）。 */
USTRUCT(BlueprintType)
struct FRollbackInteractionCompletion
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 Sequence = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	int32 Frame = INDEX_NONE;

	UPROPERTY()
	uint32 TargetCombatantId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	uint8 ActionSlot = 0;

	bool operator==(const FRollbackInteractionCompletion& Other) const
	{
		return Sequence == Other.Sequence
			&& Frame == Other.Frame
			&& TargetCombatantId == Other.TargetCombatantId
			&& ActionSlot == Other.ActionSlot;
	}

	friend FArchive& operator<<(FArchive& Ar, FRollbackInteractionCompletion& Event)
	{
		return Ar << Event.Sequence << Event.Frame << Event.TargetCombatantId << Event.ActionSlot;
	}
};

/**
 * 每个角色的持久化回滚交互同步状态（参与 ChaosMover 网络复制、状态比对与历史回滚）。
 */
USTRUCT(BlueprintType)
struct FRollbackInteractionSyncState : public FMoverDataStructBase
{
	GENERATED_BODY()

	static constexpr int32 MaxStoredCompletions = 32;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	ERollbackInteractionPhase Phase = ERollbackInteractionPhase::Idle;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	ERollbackInteractionStyle Style = ERollbackInteractionStyle::Throw;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	uint8 ActionSlot = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	int32 PhaseStartFrame = INDEX_NONE;

	/** 抓取成立的全局物理帧号，配对双方严格相等。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	int32 GrabFrame = INDEX_NONE;

	/** 当前是否为被抓/跟随方。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	bool bIsFollower = false;

	/** 配对搭档的稳定网络战斗编号（未配对时为 0）。 */
	UPROPERTY()
	uint32 PartnerCombatantId = 0;

	/** 确定性生成的双人会话编号（用于桥接 FPairedMovementSyncState 与防互撞匹配）。 */
	UPROPERTY()
	uint64 ActiveSessionId = 0;

	/** 已消费的最新本地按键序号。 */
	UPROPERTY()
	uint32 LastInputSequence = 0;

	/** 本次交互对应的发起方按键序号。 */
	UPROPERTY()
	uint32 AttackSequence = 0;

	/** 尚未或已完成的交互结算事件（固定窗口保留最近事件，回滚时自动撤销未确认的错误预测事件）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	TArray<FRollbackInteractionCompletion> Completions;

	UPROPERTY()
	FVector Anchor = FVector::ZeroVector;

	UPROPERTY()
	FVector Forward = FVector::ForwardVector;

	UPROPERTY()
	FVector StartLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	FVector TargetLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|RollbackInteraction")
	float TargetYaw = 0.0f;

	/** 是否应由 UChaosRollbackThrowMode 接管角色物理运动（不含 PairedCarry 桥接态）。 */
	UE_API bool IsThrowMovementLocked(const FRollbackInteractionActionRule* Rule = nullptr) const;

	/** 当前是否处于双人配对阶段（Holding / Throwing / PairedActive / PairedFinish）。 */
	UE_API bool IsInPairedPhase() const;

	/** 当前是否处于 PairedCarry 活跃推进或贴墙终结阶段。 */
	UE_API bool IsInPairedCarryActiveOrFinish() const;

	/** 当前是否处于非空闲阶段。 */
	bool IsBusy() const { return Phase != ERollbackInteractionPhase::Idle; }

	/** 解除交互锁并回到 Idle，保留输入消费记录与已完成结算历史。 */
	UE_API void ResetInteraction();

	/** 追加一条完成事件并维持固定上限，防止长对局同步包无限膨胀。 */
	UE_API void RecordCompletion(uint32 Sequence, int32 Frame, uint32 TargetId, uint8 InActionSlot);

	/** 由 (GrabFrame, LeaderCombatantId, AttackSequence) 确定性合成双端一致的 64 位会话编号。 */
	static UE_API uint64 ComposeDeterministicSessionId(int32 InGrabFrame, uint32 LeaderCombatantId, uint32 InAttackSequence);

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FRollbackInteractionSyncState> : public TStructOpsTypeTraitsBase2<FRollbackInteractionSyncState>
{
	enum
	{
		WithNetSerializer = true,
		WithCopy = true
	};
};

/** GT→PT 本地只读仿真配置（经 ProduceInputData 写入 LocalSimInput，物理线程绝不解引用 UObject）。 */
USTRUCT()
struct FRollbackInteractionLocalSimInput : public FMoverDataStructBase
{
	GENERATED_BODY()

	static constexpr int32 MaxActionSlots = 4;

	UPROPERTY()
	uint32 CombatantId = 0;

	UPROPERTY()
	bool bIsDeadOrDying = false;

	TArray<FRollbackInteractionActionRule, TInlineAllocator<MaxActionSlots>> ActionRules;

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual UScriptStruct* GetScriptStruct() const override;
	UE_API virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

/** 单个战斗角色在上一完成物理帧（ServerFrame - 1）的不可变值快照（供 N 人确定性裁决器读取）。 */
struct FRollbackCombatantSnapshot
{
	uint32 CombatantId = 0;
	int32 CapturedServerFrame = INDEX_NONE;
	FRollbackInteractionInputs Input;
	FRollbackInteractionSyncState State;
	FPairedMovementSyncState PairedState;
	FVector Location = FVector::ZeroVector;
	FVector Velocity = FVector::ZeroVector;
	FVector Forward = FVector::ForwardVector;
	FVector ControlForward = FVector::ForwardVector;
	bool bGrounded = false;
	bool bAvailable = true;
	TArray<FRollbackInteractionActionRule, TInlineAllocator<FRollbackInteractionLocalSimInput::MaxActionSlots>> ActionRules;

	const FRollbackInteractionActionRule* FindRule(uint8 Slot) const
	{
		return ActionRules.IsValidIndex(Slot) ? &ActionRules[Slot] : nullptr;
	}
};

/** N 人确定性回滚交互裁决输出：包含交互同步状态及需要桥接给 PairedMovement 的指令。 */
struct FRollbackCombatantStepResult
{
	FRollbackInteractionSyncState NextState;
	bool bStartPairedMovement = false;
	bool bPromotePairedWallFinish = false;
	bool bEndPairedMovement = false;
	bool bForceClearPairedMovement = false;
	uint8 ActiveActionSlot = 0;
	uint32 LeaderCombatantId = 0;
	uint32 FollowerCombatantId = 0;
	FVector InitialDirection = FVector::ForwardVector;
	FVector LeaderAnchorLocation = FVector::ZeroVector;
	FVector LeaderAnchorVelocity = FVector::ZeroVector;
	FRollbackInteractionActionRule ActiveRule;
};

namespace RollbackInteraction
{
	/** 序号 0 保留为空输入；半区间比较支持 uint32 回绕。 */
	UE_API bool IsNewerSequence(uint32 Candidate, uint32 Previous);

	/**
	 * 多角色纯确定性步进：
	 * 仅依赖不可变快照值，内部按 CombatantId 排序，输出严格独立于调用顺序与并行线程调度顺序。
	 */
	UE_API void StepWorld(
		int32 ServerFrame,
		float StepMs,
		TConstArrayView<FRollbackCombatantSnapshot> Snapshots,
		TMap<uint32, FRollbackCombatantStepResult>& OutResults);
}

#undef UE_API
