#pragma once

#include "CoreMinimal.h"
#include "MoverSimulationTypes.h"
#include "MoverTypes.h"

#include "YanWorldTriggerState.generated.h"

#define UE_API YANGAMEMOVER_API

struct FPendingPortalRequest
{
	int32 RequestId = 0;
	int32 TriggerId = 0;
	int32 ExpiresAtFrame = INDEX_NONE;

	bool IsValidAtFrame(int32 ServerFrame) const
	{
		return RequestId > 0 && ServerFrame <= ExpiresAtFrame;
	}

	bool operator==(const FPendingPortalRequest& Other) const = default;
};

struct FPortalEntry
{
	int32 TriggerId = 0;
	int32 DestinationId = 0;
	bool bEnteredFromFront = false;
	bool bConsumed = false;

	bool operator==(const FPortalEntry& Other) const = default;
};

/**
 * 世界触发器（发射板、传送门）最近一次已消费的请求序号与重触发门控，随 SyncStateCollection 参与 rollback/resim 与复制。
 *
 * 1. 请求序号去重：game 线程卡顿时 Chaos 会连跑多个固定步并复用同一份输入包，
 *    sim 侧记下最近消费的序号，相同序号不再重复触发。
 * 2. 发射板各自保留驻留锁，角色离开对应触发球后由仿真解除。
 */
USTRUCT(BlueprintType)
struct FYanWorldTriggerState : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	/** 最近一次已消费的发射请求序号，跨发射板共享；0 表示尚未消费。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|WorldTrigger")
	int32 LastLaunchRequestId = 0;

	/** 最近一次已执行的传送请求序号；0 表示尚未有过请求 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|WorldTrigger")
	int32 LastTeleportRequestId = 0;

	int32 LastAdmittedTeleportRequestId = 0;
	FPendingPortalRequest PendingTeleport;

	uint32 TeleportCount = 0;
	int32 LastTeleportTriggerId = 0;
	int32 LastTeleportDestinationId = 0;
	float TeleportCameraYaw = 0.f;
	TArray<FPortalEntry> PortalEntries;

	/** 当前已触发且尚未离开其触发球的发射板 ID，按 ID 排序。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|Mover|WorldTrigger")
	TArray<int32> ActiveLaunchTriggerIds;

	/** 离开真实边界后，防止仅在网络容差带内的请求重复弹射。 */
	TArray<int32> LaunchExitGuardTriggerIds;

	/** 发射序号是否有效且新于同步状态中的消费水位。 */
	static UE_API bool IsNewLaunchRequest(const FMoverSyncState& SyncState, int32 RequestId);

	/** 玩家是否仍驻留在刚刚触发过的同一块发射板内（未离开前禁止再次触发同一块板） */
	static bool IsLaunchTriggerActive(const FMoverSyncState& SyncState, int32 TriggerId)
	{
		const FYanWorldTriggerState* State = SyncState.SyncStateCollection.FindDataByType<FYanWorldTriggerState>();
		return TriggerId != 0 && State && State->ActiveLaunchTriggerIds.Contains(TriggerId);
	}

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
struct TStructOpsTypeTraits<FYanWorldTriggerState> : public TStructOpsTypeTraitsBase2<FYanWorldTriggerState>
{
	enum
	{
		WithNetSerializer = true
	};
};

/** 跟踪游戏线程已经播放的传送结果。 */
struct FTeleportPresentationState
{
	UE_API bool Update(const FYanWorldTriggerState* State);

private:
	uint32 Count = 0;
	int32 TriggerId = 0;
	int32 DestinationId = 0;
};

#undef UE_API
