#pragma once

#include "CoreMinimal.h"
#include "MoverTypes.h"
#include "ThrowSimulationTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

UENUM(BlueprintType)
enum class EThrowPhase : uint8
{
	Idle,
	Startup,
	Active,
	Holding,
	Throwing,
	Recovery,
	WhiffRecovery,
	TechRecovery
};

/** 帧数均指 Chaos 固定物理步；普通投不消耗 GAS 资源。配对以槽位 0 的配置为准。 */
USTRUCT(BlueprintType)
struct FThrowRules
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "120"))
	int32 StartupFrames = 5;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "120"))
	int32 ActiveFrames = 3;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "120"))
	int32 TechFrames = 9;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "240"))
	int32 ThrowFrames = 24;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "240"))
	int32 RecoveryFrames = 18;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "240"))
	int32 WhiffRecoveryFrames = 24;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "240"))
	int32 TechRecoveryFrames = 18;

	/** 角色中心之间的最大水平距离。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ForceUnits = "cm"))
	float Range = 180.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "0", ForceUnits = "cm"))
	float MaxHeightDifference = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ClampMax = "89", ForceUnits = "degrees"))
	float HalfAngleDegrees = 60.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ForceUnits = "cm"))
	float HoldSeparation = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "1", ForceUnits = "cm"))
	float ThrowDistance = 260.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "0", ForceUnits = "cm"))
	float ThrowHeight = 100.0f;

	/** 校验程序化构造的配置，不能只依赖编辑器 Clamp 元数据。 */
	UE_API bool IsValid() const;
};

/** 单调递增的按键序号持续上传；重复输入和外推不会重复发起投技。 */
USTRUCT()
struct FThrowInputs : public FMoverDataStructBase
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 PressSequence = 0;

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

/** 一次投出完成事件；目标槽位属于固定配对，配对生命周期内不得换人。 */
USTRUCT(BlueprintType)
struct FThrowCompletion
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 Sequence = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 Frame = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly)
	int32 TargetSlot = INDEX_NONE;

	/** 比较事件身份与结果，供历史校正使用。 */
	bool operator==(const FThrowCompletion& Other) const
	{
		return Sequence == Other.Sequence && Frame == Other.Frame && TargetSlot == Other.TargetSlot;
	}

	/** 与同步状态一起序列化，不传输游戏线程对象引用。 */
	friend FArchive& operator<<(FArchive& Ar, FThrowCompletion& Event)
	{
		return Ar << Event.Sequence << Event.Frame << Event.TargetSlot;
	}
};

/** 每个角色的完整投技历史。离散状态插值不提前消费未来输入或未来命中。 */
USTRUCT(BlueprintType)
struct FThrowSyncState : public FMoverDataStructBase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	EThrowPhase Phase = EThrowPhase::Idle;

	UPROPERTY(BlueprintReadOnly)
	int32 PhaseStartFrame = INDEX_NONE;

	/** 抓取发生的帧，双方用同一值识别一次配对。 */
	UPROPERTY(BlueprintReadOnly)
	int32 GrabFrame = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly)
	bool bVictim = false;

	UPROPERTY()
	uint32 LastInputSequence = 0;

	/** 本次起手消耗的按键序号；被抓方保存抓取方的序号。 */
	UPROPERTY()
	uint32 AttackSequence = 0;

	/** 本次固定对局的完成事件；由同步历史恢复，不因后续投技或游戏线程确认而删除。 */
	UPROPERTY(BlueprintReadOnly)
	TArray<FThrowCompletion> Completions;

	/** 最近完成事件的摘要，保留现有读取接口；结算必须查询 Completions。 */
	UPROPERTY()
	uint32 CompletedSequence = 0;

	UPROPERTY()
	int32 CompletionFrame = INDEX_NONE;

	UPROPERTY()
	FVector Anchor = FVector::ZeroVector;

	UPROPERTY()
	FVector Forward = FVector::ForwardVector;

	UPROPERTY()
	FVector StartLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly)
	FVector TargetLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly)
	float TargetYaw = 0.0f;

	/** 是否正在接管角色运动。 */
	UE_API bool IsMovementLocked() const;

	/** 解除配对并恢复自由运动，保留输入消费记录与已完成结算记录。 */
	UE_API void ResetInteraction();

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
struct TStructOpsTypeTraits<FThrowInputs> : public TStructOpsTypeTraitsBase2<FThrowInputs>
{
	enum { WithNetSerializer = true };
};

template <>
struct TStructOpsTypeTraits<FThrowSyncState> : public TStructOpsTypeTraitsBase2<FThrowSyncState>
{
	enum { WithNetSerializer = true };
};

/** 从同一物理步开始处取得的值快照，不持有 Actor 或 ASC。 */
struct FThrowParticipantSnapshot
{
	int32 FighterSlot = INDEX_NONE;
	FThrowInputs Input;
	FThrowSyncState State;
	FVector Location = FVector::ZeroVector;
	FVector Forward = FVector::ForwardVector;
	bool bGrounded = false;
	bool bAvailable = true;
};

namespace ThrowSimulation
{
	/** 序号 0 保留为空输入；比较支持 uint32 回绕。 */
	UE_API bool IsNewerSequence(uint32 Candidate, uint32 Previous);

	/** 根据两份旧快照计算两份新状态，结果不依赖角色的线程执行顺序。 */
	UE_API void StepPair(const FThrowRules& Rules, int32 ServerFrame,
		const FThrowParticipantSnapshot& First, const FThrowParticipantSnapshot& Second,
		FThrowSyncState& OutFirst, FThrowSyncState& OutSecond);
}

#undef UE_API
