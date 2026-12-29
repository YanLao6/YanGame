#pragma once

#include "CoreMinimal.h"
#include "Engine/NetSerialization.h"
#include "Net/Serialization/FastArraySerializer.h"

#include "SukunaSlashTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AChaosDestructibleActor;
class ASlashScarManager;
struct FChaosConnectionCutLog;
struct FSlashScarLog;

/** 常驻 Chaos 可破坏 Actor 的结构锚定模式。 */
UENUM(BlueprintType)
enum class EChaosDestructibleAnchorMode : uint8
{
	/** 不做自动锚定，整体自由受重力与物理场作用（小型自由物件）。 */
	None,
	/** 仅锚定底部基底带（柱子、报刊亭、花坛、路障、街具、树木、摩天楼底座）；斩穿截面后上段自动脱离倾倒。 */
	BottomBase,
	/** 锚定底、顶与左右外围边框（大型围墙、天桥桥面），普通窄刃斩击可在墙身中段轰出真实 3D 切缝而不整体倒塌。 */
	PerimeterFrame,
	/** 摩天楼单层外围锚定模式：普通斩击仅在楼层外墙轰出 3D 豁口，仅当特殊技能具备断楼权限时才解锁上层锚点引发整段坍塌。 */
	SkyscraperFloorBand
};

/** 世界空间中的有界宿傩斩击参数，用于向 Chaos 物理场调度器与可破坏目标提交斩击请求。 */
USTRUCT(BlueprintType)
struct FWorldBoundedSlash
{
	GENERATED_BODY()

	/** 斩击射线在目标入射面的基准位置（或斩击窗口起点）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector CutOrigin = FVector::ZeroVector;

	/** 切面单位法线，垂直于挥刀平面（对应定向薄盒物理场的 Z 厚度轴）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector PlaneNormal = FVector::UpVector;

	/** 斩击穿透推进方向（与 PlaneNormal 正交，对应定向薄盒物理场的 X 深度轴）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector CutForward = FVector::ForwardVector;

	/** 刀面在入射点处的半宽（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HalfWidthCm = 300.0f;

	/** 刀面沿 CutForward 方向的穿透深度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float DepthCm = 500.0f;

	/** 定向薄盒 Chaos 物理场沿 PlaneNormal 方向的切缝厚度（cm）；<= 0 时使用 Profile 默认窄缝厚度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float BladeThicknessCm = 0.0f;

	/** 施加于刀线窄带内的外部断裂应力（ExternalClusterStrain）；<= 0 时按 ChargeAlpha 从 Profile 插值计算。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ExternalStrain = 0.0f;

	/** 切开碎块沿切面推进方向赋予的剪切速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ShearSlideSpeed = 200.0f;

	/** 切开碎块沿法线方向赋予的微小分离速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SeparationSpeed = 50.0f;

	/** 本次斩击的蓄力归一化进度 [0, 1]，用于插值断裂应力与演出缩放。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ChargeAlpha = 0.0f;

	/** 是否具备解锁摩天楼上层锚点并触发整段坍塌的特殊技能权限（普通斩击默认关闭）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bCanCollapseSkyscrapers = false;
};

/** 不可破坏静态表面（地面/道路/桥梁/远景）同步斩痕记录。 */
USTRUCT()
struct FSlashScarEventRecord : public FFastArraySerializerItem
{
	GENERATED_BODY()

	/** 全局单调递增斩痕序号。 */
	UPROPERTY()
	int32 EventId = 0;

	/** 世界空间斩痕中心位置。 */
	UPROPERTY()
	FVector_NetQuantize10 WorldLocation = FVector::ZeroVector;

	/** 世界空间命中表面法线。 */
	UPROPERTY()
	FVector_NetQuantizeNormal SurfaceNormal = FVector::UpVector;

	/** 世界空间刀面与表面交线延伸方向。 */
	UPROPERTY()
	FVector_NetQuantizeNormal SlashAxis = FVector::ForwardVector;

	/** 斩痕全长（cm）。 */
	UPROPERTY()
	uint16 LengthCm = 240;

	/** 斩痕宽度（cm）。 */
	UPROPERTY()
	uint16 WidthCm = 42;

	UE_API void PostReplicatedAdd(const FSlashScarLog& InArraySerializer);
	UE_API void PostReplicatedChange(const FSlashScarLog& InArraySerializer);
};

/** 静态表面宿傩斩痕的增量网络同步容器，支持实时增量同步与晚加入重放。 */
USTRUCT()
struct FSlashScarLog : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FSlashScarEventRecord> Items;

	UPROPERTY(NotReplicated)
	TWeakObjectPtr<ASlashScarManager> OwnerManager;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FSlashScarEventRecord, FSlashScarLog>(Items, DeltaParms, *this);
	}
};

template <>
struct TStructOpsTypeTraits<FSlashScarLog> : public TStructOpsTypeTraitsBase2<FSlashScarLog>
{
	enum
	{
		WithNetDeltaSerializer = true
	};
};

/** 单次宿傩斩击在 Chaos 几何体连接图上切断的边集与切面滑落参数，用于多人与晚加入确定性同步内部集群分裂。 */
USTRUCT()
struct FChaosConnectionCutRecord : public FFastArraySerializerItem
{
	GENERATED_BODY()

	/** 单 Actor 内单调递增的断连序号。 */
	UPROPERTY()
	int32 CutId = 0;

	/** 被切断的无向连接边列表，每个 uint32 以 (LowTransformIdx << 16) | HighTransformIdx 打包。 */
	UPROPERTY()
	TArray<uint32> SeveredEdgePairs;

	/** 世界空间切面原点，用于判定脱离集群位于切面哪一侧以施加对称分离速度。 */
	UPROPERTY()
	FVector_NetQuantize10 PlaneOrigin = FVector::ZeroVector;

	/** 世界空间切面法线。 */
	UPROPERTY()
	FVector_NetQuantizeNormal PlaneNormal = FVector::UpVector;

	/** 世界空间斩击推进方向。 */
	UPROPERTY()
	FVector_NetQuantize10 CutForward = FVector::ForwardVector;

	/** 脱离动态集群沿切面推进方向获得的滑落速度（cm/s）。 */
	UPROPERTY()
	float ShearSlideSpeed = 0.0f;

	/** 脱离动态集群沿切面法线方向获得的分离速度（cm/s）。 */
	UPROPERTY()
	float SeparationSpeed = 0.0f;

	/** 脱离动态集群附加的翻滚角速度（rad/s）。 */
	UPROPERTY()
	float TumbleSpeedRad = 0.0f;

	/** 将两个 TransformIndex 规范化打包为顺序无关的边键值。 */
	static UE_API uint32 PackEdgePair(int32 TransformIdxA, int32 TransformIdxB);

	/** 解包边键值为升序排列的两个 TransformIndex。 */
	static UE_API void UnpackEdgePair(uint32 PackedPair, int32& OutTransformIdxA, int32& OutTransformIdxB);

	UE_API void PostReplicatedAdd(const FChaosConnectionCutLog& InArraySerializer);
	UE_API void PostReplicatedChange(const FChaosConnectionCutLog& InArraySerializer);
};

/** 单个 AChaosDestructibleActor 的增量同步连接切断日志容器。 */
USTRUCT()
struct FChaosConnectionCutLog : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FChaosConnectionCutRecord> Items;

	UPROPERTY(NotReplicated)
	TWeakObjectPtr<AChaosDestructibleActor> OwnerActor;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FChaosConnectionCutRecord, FChaosConnectionCutLog>(Items, DeltaParms, *this);
	}
};

template <>
struct TStructOpsTypeTraits<FChaosConnectionCutLog> : public TStructOpsTypeTraitsBase2<FChaosConnectionCutLog>
{
	enum
	{
		WithNetDeltaSerializer = true
	};
};

#undef UE_API
