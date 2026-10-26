#pragma once

#include "CoreMinimal.h"
#include "MoverTypes.h"
#include "WorldTriggerInputs.generated.h"

#define UE_API YANGAMEMOVER_API

/** 独立的 Mover 输入数据块，由所属输入组件写入并随 InputCollection 复制。 */
USTRUCT(BlueprintType)
struct FWorldTriggerInputs : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	/**
	 * 踩中世界发射板的意图（单帧脉冲）。写入：UYanWorldTriggerInputComponent；
	 * 读取：UChaosCharacterLaunchPadCheck。
	 *
	 * 发射板是世界 Actor，其重叠回调在 game thread；若由回调直接向 Mover 入队效果，
	 * 该效果不可回滚，客户端预测出的弹射会被服务器状态抹掉。故与冲刺同路：
	 * 本地受控端把意图写进输入包，两端各自在 sim 内以可回滚方式施加。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsWorldLaunch = false;

	/**
	 * 发射请求的自增序号（从 1 起，回绕时跳过 0）。仅在 bWantsWorldLaunch 为真的那一帧有意义。
	 *
	 * 输入包按 game 帧生产、按物理步消费：game 线程卡顿时同一份输入包会被连续多个物理步复用，
	 * 单看脉冲位每一步都会再触发一次。sim 侧把已消费的序号记进 FYanWorldTriggerState，相同序号不再触发。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	uint8 WorldLaunchRequestId = 0;

	/**
	 * 发射板给出的叠加速度（世界空间，cm/s）。随包上传而非 sim 侧重算：
	 * 速度取决于发射板参数与 Pawn 朝向，物理线程访问不到 Actor。仅在 bWantsWorldLaunch 为真的那一帧有意义。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector WorldLaunchVelocity = FVector::ZeroVector;

	/**
	 * 踩中传送门的意图（单帧脉冲）。写入：UYanWorldTriggerInputComponent；
	 * 读取：UChaosCharacterTeleporterCheck。与 bWantsWorldLaunch 同一契约。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWantsWorldTeleport = false;

	/** 传送请求的自增序号，与 WorldLaunchRequestId 同一契约 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	uint8 WorldTeleportRequestId = 0;

	/** 传送目标位置（世界空间），仅在 bWantsWorldTeleport 为真的那一帧有意义 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector WorldTeleportLocation = FVector::ZeroVector;

	/** 传送后的朝向（世界空间） */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FRotator WorldTeleportRotation = FRotator::ZeroRotator;

	/** true 则传送成功后把速度覆盖为 WorldTeleportExitVelocity，false 保留按旋转差转向后的入口速度 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	bool bWorldTeleportOverridesVelocity = false;

	/** 传送后的出口速度（世界空间，cm/s），仅 bWorldTeleportOverridesVelocity 为真时生效 */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Yan")
	FVector WorldTeleportExitVelocity = FVector::ZeroVector;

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
