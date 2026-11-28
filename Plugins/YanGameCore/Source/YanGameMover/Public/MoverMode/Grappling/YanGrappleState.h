#pragma once

#include "CoreMinimal.h"
#include "MoverSimulationTypes.h"
#include "MoverTypes.h"

#include "YanGrappleState.generated.h"

#define UE_API YANGAMEMOVER_API

/**
 * 钩锁会话的权威同步状态，随 SyncStateCollection 参与回滚重演与网络复制。
 *
 * 在 bIsGrapplingActive 上升沿创建、落回 false 时移除（平时不在集合中，零带宽开销）：
 *  - 记录本次钩锁的起始仿真时刻，供 EnterCheck / ExitCheck 在物理线程强制执行最长持续时长，
 *    同时允许钩锁途中短暂擦地切回 Walking 后继续沿用同一会话计时而不被重置；
 *  - 锁定初始锚点快照与目标动静属性，防止作弊客户端每帧前移锚点实现无限自由飞行。
 */
USTRUCT(BlueprintType)
struct FYanGrappleState : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	/** 钩锁会话起始仿真时刻（毫秒） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|Grappling")
	double GrappleStartSimTimeMs = 0.0;

	/** 首次进入钩锁时记录的汇合锚点（世界空间） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|Grappling")
	FVector InitialAnchorPoint = FVector::ZeroVector;

	/** 首次进入钩锁时记录的钩头位置（世界空间） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|Grappling")
	FVector InitialHookLocation = FVector::ZeroVector;

	/** 本次钩锁在入口处是否命中了动态 Pawn（false 表示静态墙体，锚点不允许大幅漂移） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|Grappling")
	bool bHookedDynamicTarget = false;

	/** 当前钩锁会话是否已超过允许的最长持续时长 */
	static UE_API bool IsDurationExpired(const FMoverSyncState& SyncState, double CurrentSimTimeMs, float MaxDurationMs);

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void                  ToString(FAnsiStringBuilderBase& Out) const override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FYanGrappleState> : public TStructOpsTypeTraitsBase2<FYanGrappleState>
{
	enum
	{
		WithNetSerializer = true
	};
};

/**
 * 「上一物理步输入包带有 bWantsToBreakFree」标记，无数据字段，平时不占带宽。
 *
 * 配合 FYanLayeredMove_Clinch / FYanLayeredMove_WallGrind 的 BreakFreeUnlockSimTimeMs 使用：
 * 作弊者若在眩晕期间常驻置 bWantsToBreakFree = true，既无法在眩晕期内提前解除，
 * 也不会在眩晕到期那一帧自动触发，必须在解锁后产生新的按键上升沿方可挣脱。
 */
USTRUCT(BlueprintType)
struct FYanBreakFreePulseState : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	static UE_API bool WasBreakFreePressedLastStep(const FMoverSyncState& SyncState);

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FYanBreakFreePulseState> : public TStructOpsTypeTraitsBase2<FYanBreakFreePulseState>
{
	enum
	{
		WithNetSerializer = true
	};
};

#undef UE_API
