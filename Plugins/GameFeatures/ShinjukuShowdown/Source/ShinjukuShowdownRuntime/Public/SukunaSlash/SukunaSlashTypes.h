#pragma once

#include "CoreMinimal.h"
#include "Chaos/ChaosEngineInterface.h"
#include "Engine/NetSerialization.h"
#include "Net/Serialization/FastArraySerializer.h"

#include "SukunaSlashTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AChaosDestructibleActor;
class ASlashScarManager;
struct FChaosConnectionCutLog;
struct FSlashScarLog;

/** 脱离的一级 Chaos 碎块在辅助距离场静态网格实例池中的同步策略。 */
UENUM(BlueprintType)
enum class EChaosDistanceFieldSyncMode : uint8
{
	/** 碎块脱离或移位超阈值后立即隐藏对应距离场实例，实时为 Lumen 与 GPU 距离场碰撞打开切口。 */
	HideOnDetach,
	/** 碎块脱离后低频跟随更新对应距离场实例变换，适用于大体积完整倒塌结构。 */
	TrackWhileMoving
};

/** 一次切口断连或碎块断裂触发的 GPU 二级碎屑喷发载荷。 */
USTRUCT(BlueprintType)
struct FChaosSecondaryDebrisBurst
{
	GENERATED_BODY()

	/** 爆发中心的世界位置（切面中点或碎块断裂点）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Origin = FVector::ZeroVector;

	/** 切面单位法线或断裂面法线。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector PlaneNormal = FVector::UpVector;

	/** 切向推进或主飞散方向。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector ShearForward = FVector::ForwardVector;

	/** 沿切缝宽度的半尺寸（cm），用于线性散布切缝二级碎屑。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ForceUnits = cm, ClampMin = "0.0"))
	float HalfWidthCm = 120.0f;

	/** 沿切缝深度的半尺寸（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ForceUnits = cm, ClampMin = "0.0"))
	float HalfDepthCm = 120.0f;

	/** 继承自斩击切向滑移或断裂刚体的初速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector InheritedVelocity = FVector::ZeroVector;

	/** 本次期望喷发的二级碎块数量（<= 0 时由 Profile 自动按切缝尺度换算）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0"))
	int32 BurstCount = 0;

	/** 二级碎块相对默认尺寸的缩放倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.1"))
	float DebrisScale = 1.0f;

	/** 触发碎屑对应的物理表面材质，用于匹配混凝土/木质/玻璃等不同二级碎屑 Niagara 系统。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TEnumAsByte<EPhysicalSurface> SurfaceType = SurfaceType_Default;

	/** true 表示来自宿傩单面断连切缝，false 表示来自常规 Chaos 碎块断裂事件。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bFromConnectionCut = true;
};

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

/** 联机同步的 Chaos 破坏碎块时间暂停/慢动作状态载荷。 */
USTRUCT(BlueprintType)
struct FChaosDebrisTimeDilationState
{
	GENERATED_BODY()

	/** 单调递增的场次序号，用于区分新开与提前解除事件。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 FieldId = 0;

	/** 当前时间暂停/慢动作场是否处于激活状态。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bActive = false;

	/** 碎块目标时间倍率（0 表示彻底悬停静止，0.02~0.08 表示极度慢动作漂浮）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TargetTimeScale = 0.03f;

	/** 服务端权威开启时间戳（AGameStateBase::GetServerWorldTimeSeconds）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double ServerStartTime = 0.0;

	/** 服务端权威自动结束时间戳；<= 0 表示不自动过期直至手动解除。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double ServerEndTime = 0.0;

	/** 新切出的碎块在进入慢动作前以正常流速滑出切缝的缓冲时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float PostCutDelaySeconds = 0.10f;

	/** 由正常流速过渡到 TargetTimeScale 的缓入时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float EaseInDuration = 0.15f;

	/** 到期或提前解除时恢复到正常流速的缓出时长（秒）；0 表示瞬间恢复满重力下落。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float EaseOutDuration = 0.0f;

	/** 局部球形作用中心；当 RadiusCm <= 0 时忽略中心并对全图碎块生效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector_NetQuantize10 Origin = FVector::ZeroVector;

	/** 局部球形作用半径（cm）；<= 0 表示全图所有动态破坏碎块均受影响。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float RadiusCm = 0.0f;

	/** 判断给定世界坐标是否落入本慢动作场的影响范围内。 */
	UE_API bool AffectsWorldLocation(const FVector& WorldLocation) const;

	/**
	 * 在给定的服务器同步时刻求值某碎块的等效时间倍率 [0, 1]。
	 *
	 * @param CurrentServerTime 当前服务器同步时间（秒）
	 * @param ParticleSpawnServerTime 该碎块产生时的服务器时间（早于场开启时间则立即受场控制）
	 * @return 等效时间缩放倍率，1.0 表示完全正常速度
	 */
	UE_API float EvaluateEffectiveScaleAtTime(double CurrentServerTime, double ParticleSpawnServerTime = -1.0) const;

	/** 判断给定服务器时刻该场是否仍在产生慢动作效果（含缓出窗口）。 */
	UE_API bool IsEffectivelyActiveAtTime(double CurrentServerTime) const;
};

#undef UE_API
