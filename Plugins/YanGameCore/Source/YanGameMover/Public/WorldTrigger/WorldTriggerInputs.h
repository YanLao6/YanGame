#pragma once

#include "CoreMinimal.h"
#include "MoverTypes.h"
#include "WorldTriggerInputs.generated.h"

#define UE_API YANGAMEMOVER_API

/**
 * 独立的 Mover 输入数据块，由所属输入组件写入并随 InputCollection 复制。
 *
 * 为防止客户端伪造任意落点坐标与速度，输入包仅携带触发器标识（TriggerId）、去重序号及受限离散选择，
 * 真正的空间距离校验、出口位姿与叠加速度全部由双端仿真从 FYanWorldTriggerRegistry 快照独立算出。
 */
USTRUCT(BlueprintType)
struct FWorldTriggerInputs : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	/** 踩中世界发射板的意图（单帧脉冲）。写入：UWorldTriggerInputComponent；读取：UChaosCharacterLaunchPadCheck。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsWorldLaunch = false;

	/** 发射请求的自增序号（从 1 起，MAX_int32 后回绕到 1），仅脉冲帧有效。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 WorldLaunchRequestId = 0;

	/** 被踩中的发射板标识（由 UYanWorldTriggerSubsystem 分配），仅脉冲帧有效 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 WorldLaunchTriggerId = 0;

	/** 踩中传送门的意图（单帧脉冲）。写入：UWorldTriggerInputComponent；读取：UChaosCharacterTeleporterCheck。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsWorldTeleport = false;

	/** 传送请求的自增序号，从 1 起，回绕时跳过 0 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 WorldTeleportRequestId = 0;

	/** 被踩中的入口传送门标识（由 UYanWorldTriggerSubsystem 分配），仅脉冲帧有效 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	int32 WorldTeleportTriggerId = 0;

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void                  Merge(const FMoverDataStructBase& From) override;
	UE_API virtual void                  ToString(FAnsiStringBuilderBase& Out) const override;
	UE_API virtual void                  AddReferencedObjects(FReferenceCollector& Collector) override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FWorldTriggerInputs> : public TStructOpsTypeTraitsBase2<FWorldTriggerInputs>
{
	enum
	{
		WithNetSerializer = true
	};
};

#undef UE_API
