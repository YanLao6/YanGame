#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/NetSerialization.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "PhysicsEngine/AggregateGeom.h"

#include "SukunaSlashTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class ASliceableBuildingActor;
class ASliceableWorldDestructionManager;
class UStaticMesh;
struct FSliceOperationLog;
struct FWorldDestructionLog;

/** 建筑被斩击分离后的子块物理与交互分级。 */
UENUM(BlueprintType)
enum class ESlicePieceGrade : uint8
{
	/** 足够大：保留碰撞、可作为掩体或刚体砸落，且仍可继续被斩击。 */
	Interactive,
	/** 过小、过薄或超过最大递归代数：无碰撞、不可再斩击，降级为纯客户端表现碎屑。 */
	Debris,
	/** 极小数值退化薄片：丢弃不计入有效分离块。 */
	Degenerate
};

/** 大地图场景资产的宿傩斩击四级破坏分类。 */
UENUM(BlueprintType)
enum class ESliceSurfaceTier : uint8
{
	/** 任意角度真切割：命中后按需实体化为 ASliceableBuildingActor，未切穿则无损回滚。 */
	Tier1_InteractiveSlice,
	/** 摩天楼分层结构：普通斩击仅在建筑表面留斩痕贴图，仅当特殊技能开启断楼权限时才触发整段上层塔体滑落坍塌。 */
	Tier2_SkyscraperSection,
	/** 轻小街具与植被：射线可穿透，隐藏原实例并在客户端按刀面高速一劈两半（残桩+飞散）。 */
	Tier3_CosmeticProp,
	/** 不可切基底与远景：保持静态碰撞不变，沿刀面交线留下持久化斩痕 Decal 与碎石视觉。 */
	Tier4_SurfaceScar,
	/** 完全忽略，不参与破坏与斩痕结算。 */
	Ignore
};

/** 全局破坏管理器通过 FastArray 复制的确定性世界破坏事件类型。 */
UENUM()
enum class EWorldDestructionEventType : uint8
{
	/** 隐藏原静态网格或 ISM 实例（通常伴随按需生成的 ASliceableBuildingActor）。 */
	HideSourceTarget,
	/** 摩天楼塔体在指定切面发生整段上层错位滑落坍塌。 */
	SkyscraperCollapse,
	/** 轻小街具或植被按真实刀面在客户端高速劈成残桩与飞散上半截。 */
	CosmeticPropSplit,
	/** 不可切表面或未切穿墙面留下持久化宿傩斩痕 Decal。 */
	SurfaceScar
};

/** 世界空间中的有界宿傩斩击参数，用于向可斩击目标提交切割请求。 */
USTRUCT(BlueprintType)
struct FWorldBoundedSlash
{
	GENERATED_BODY()

	/** 斩击射线在目标入射面的基准位置（或斩击窗口起点）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector CutOrigin = FVector::ZeroVector;

	/** 切面单位法线，垂直于挥刀平面。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector PlaneNormal = FVector::UpVector;

	/** 斩击穿透推进方向（与 PlaneNormal 正交，决定深度轴）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector CutForward = FVector::ForwardVector;

	/** 刀面在入射点处的半宽（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HalfWidthCm = 300.0f;

	/** 刀面沿 CutForward 方向的穿透切割深度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float DepthCm = 500.0f;

	/** 切下脱离地基块时附加的沿切面剪切滑落速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ShearSlideSpeed = 180.0f;

	/** 切下脱离地基块时附加的沿法线微小分离速度（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SeparationSpeed = 45.0f;

	/** 本次斩击的蓄力归一化进度 [0, 1]，用于演出缩放与特殊技能判定。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ChargeAlpha = 0.0f;

	/** 是否具备直接斩断 Tier 2 摩天楼整段塔体的特殊技能权限（普通斩击默认关闭）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bCanCollapseSkyscrapers = false;

	/** 是否忽略大地图普通斩击的单物体最大尺寸上限（普通斩击默认关闭）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bIgnoreMaxTargetSize = false;
};

/**
 * 源块局部空间中的有界切割量化请求。
 *
 * 服务端与客户端均使用 Quantize() 后的同一组参数送入 FMeshSliceSolver，
 * 以确保跨端拓扑、体积分级与地基锚定判定结果一致。
 */
USTRUCT()
struct FBoundedSliceRequest
{
	GENERATED_BODY()

	/** 源块局部空间中的切面原点（0.1 cm 精度量化）。 */
	UPROPERTY()
	FVector_NetQuantize10 LocalPlaneOrigin = FVector::ZeroVector;

	/** 源块局部空间中的切面单位法线。 */
	UPROPERTY()
	FVector_NetQuantizeNormal LocalPlaneNormal = FVector::UpVector;

	/** 源块局部空间中的有界刀面深度推进单位方向（与法线正交）。 */
	UPROPERTY()
	FVector_NetQuantizeNormal LocalCutForward = FVector::ForwardVector;

	/** 有界刀面半宽（cm，向上量化为 1 cm 整数）。 */
	UPROPERTY()
	uint16 HalfWidthCm = 300;

	/** 有界刀面沿 LocalCutForward 的穿透深度（cm，量化为 1 cm 整数）。 */
	UPROPERTY()
	uint16 DepthCm = 500;

	/** 沿切面的剪切滑落速度（cm/s）。 */
	UPROPERTY()
	uint16 ShearSlideSpeed = 180;

	/** 沿法线的微小分离速度（cm/s）。 */
	UPROPERTY()
	uint16 SeparationSpeed = 45;

	/** 将浮点输入就地量化为与网络传输完全等价的确定性数值。 */
	UE_API void QuantizeInPlace();

	/** 判断本请求是否包含合法的法线、前向与有效刀面尺寸。 */
	UE_API bool IsValid() const;

	UE_API bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);
};

template <>
struct TStructOpsTypeTraits<FBoundedSliceRequest> : public TStructOpsTypeTraitsBase2<FBoundedSliceRequest>
{
	enum
	{
		WithNetSerializer = true
	};
};

/** 供后台工作线程读取的纯值切割求解配置，不包含任何 UObject 引用。 */
struct FMeshSliceSolverConfig
{
	/** 保留碰撞与可再斩击资格的最小体积阈值（cm³，例如 1m³ = 1,000,000 cm³）。 */
	double MinInteractiveVolumeCm3 = 600000.0;

	/** 保留碰撞与可再斩击资格的最小厚度阈值（cm，取包围盒最短轴）。 */
	double MinInteractiveThicknessCm = 35.0;

	/** 判定为数值退化薄片并丢弃的极小体积阈值（cm³）。 */
	double DegenerateVolumeCm3 = 2000.0;

	/** 允许递归再斩击的最大代数（整栋原始建筑为 0，达到该代数后的子块降级为 Debris）。 */
	int32 MaxSliceGeneration = 4;

	/** 原始建筑局部空间底部地基锚定区高度（cm）；顶点低于该高度视为接触地基。 */
	double AnchorHeightCm = 25.0;

	/** 判定子块仍连着地基所需的最小锚定接触底面占比（相对原建筑底面积）或绝对接触点数下限。 */
	double MinAnchorContactRatio = 0.03;

	/** 当源块处于地基锚定态时，是否要求至少存在一个脱离地基的子块才判定切割有效。 */
	bool bRequireUnanchoredPieceFromAnchoredSource = true;

	/** 是否兼容带开放底面或轻微非流形边的真实美术建筑资产（仅封口切平面环并启用稳健体积估算）。 */
	bool bAllowOpenSourceMeshFallback = false;

	/** 切口新生成封口面使用的材质槽索引。 */
	int32 CapMaterialID = 1;

	/** 切口平面 UV 缩放（每米对应的世界尺寸，cm）。 */
	double CapUVWorldDimensionCm = 200.0;

	/** 有界刀面边界判定容差（cm），防止切面刚好擦在棱边时因浮点误差漏切。 */
	double EdgeBoundsToleranceCm = 2.0;

	/** 刀面入射前沿朝向射入反方向的宽容余量（cm），避免旋转建筑突出尖角落在射线间隙时漏切。 */
	double EntryBackToleranceCm = 35.0;

	/** 简化凸包目标面数上限，控制 Chaos 刚体碰撞开销。 */
	int32 ConvexHullTargetFaceCount = 24;

	/** 凸包最短轴安全厚度（cm），防止极薄平面凸包触发物理不稳定。 */
	double ConvexHullMinDimensionCm = 5.0;
};

/** 几何求解器产出的单个独立子块结果（纯 C++ 数据，可在后台线程构造并移交主线程）。 */
struct FSlicedPieceResult
{
	UE::Geometry::FDynamicMesh3 Mesh;
	FKAggregateGeom ConvexCollision;
	double VolumeCm3 = 0.0;
	FVector LocalBoundsMin = FVector::ZeroVector;
	FVector LocalBoundsMax = FVector::ZeroVector;
	FVector LocalBoundsExtent = FVector::ZeroVector;
	FVector LocalCenter = FVector::ZeroVector;
	ESlicePieceGrade Grade = ESlicePieceGrade::Degenerate;
	bool bIsAnchored = false;
	int32 Generation = 0;

	/** 返回每个子块在位图中编码的权威状态：bit0=Interactive，bit1=Anchored。 */
	uint8 EncodeStateBits() const
	{
		uint8 Bits = 0;
		if (Grade == ESlicePieceGrade::Interactive)
		{
			Bits |= 0x1;
		}
		if (bIsAnchored)
		{
			Bits |= 0x2;
		}
		return Bits;
	}
};

/** Tier 3 轻小街具与树木高速双半劈开结果（无封闭流形与凸包约束）。 */
struct FCosmeticSplitResult
{
	/** 留在原地的底部残桩网格（若整块被切飞则为空）。 */
	UE::Geometry::FDynamicMesh3 StumpMesh;

	/** 沿刀面飞散的上半截或整块网格。 */
	UE::Geometry::FDynamicMesh3 FlyingMesh;

	/** 飞散半截在局部空间中的几何中心，用于绕质心翻滚与尾段缩容。 */
	FVector FlyingLocalCenter = FVector::ZeroVector;

	/** 是否成功产出了留在原地的底部残桩。 */
	bool bHasStump = false;

	/** 是否成功产出了飞散半截。 */
	bool bHasFlying = false;
};

/** 组合多个 StaticMesh 构建统一动态网格时使用的单组件输入描述。 */
struct FStaticMeshMergeEntry
{
	const UStaticMesh* StaticMesh = nullptr;
	FTransform RelativeTransform = FTransform::Identity;
	int32 MaterialSlotOffset = 0;
};

/** 单条已生效的确定性切割操作记录，通过 FastArray 增量复制给所有客户端。 */
USTRUCT()
struct FSliceOperationRecord : public FFastArraySerializerItem
{
	GENERATED_BODY()

	/** 建筑内单调递增的操作序号（从 1 开始）。 */
	UPROPERTY()
	int32 OperationId = 0;

	/** 本次被切割的源块 ID（初始整栋建筑为 0）。 */
	UPROPERTY()
	int32 SourcePieceId = 0;

	/** 源块局部空间的量化有界切割请求。 */
	UPROPERTY()
	FBoundedSliceRequest Request;

	/** 切分后产出子块的首个权威 PieceId（后续子块按确定性排序依次递增）。 */
	UPROPERTY()
	int32 FirstChildPieceId = 0;

	/** 本次切割产出的有效子块数量（至少为 2）。 */
	UPROPERTY()
	uint8 NumChildren = 0;

	/** 最多记录前 4 个子块在服务端的权威分级与锚定标志（每块 2 bit：bit0=Interactive，bit1=Anchored）。 */
	UPROPERTY()
	uint8 ChildStateMask = 0;

	UE_API void PostReplicatedAdd(const FSliceOperationLog& InArraySerializer);
	UE_API void PostReplicatedChange(const FSliceOperationLog& InArraySerializer);

	/** 从 ChildStateMask 解码指定子块索引是否为 Interactive 级。 */
	bool IsChildInteractive(int32 ChildIndex) const
	{
		if (ChildIndex < 0 || ChildIndex >= 4)
		{
			return false;
		}
		return ((ChildStateMask >> (ChildIndex * 2)) & 0x1) != 0;
	}

	/** 从 ChildStateMask 解码指定子块索引是否仍连着地基。 */
	bool IsChildAnchored(int32 ChildIndex) const
	{
		if (ChildIndex < 0 || ChildIndex >= 4)
		{
			return false;
		}
		return ((ChildStateMask >> (ChildIndex * 2)) & 0x2) != 0;
	}
};

/** 建筑切割历史的增量网络同步容器，支持实时增量同步与晚加入（JIP）重放。 */
USTRUCT()
struct FSliceOperationLog : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FSliceOperationRecord> Items;

	UPROPERTY(NotReplicated)
	TWeakObjectPtr<ASliceableBuildingActor> OwnerBuilding;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FSliceOperationRecord, FSliceOperationLog>(Items, DeltaParms, *this);
	}
};

template <>
struct TStructOpsTypeTraits<FSliceOperationLog> : public TStructOpsTypeTraitsBase2<FSliceOperationLog>
{
	enum
	{
		WithNetDeltaSerializer = true
	};
};

/** 跨网络稳定寻址关卡中任意 StaticMeshComponent 或 InstancedStaticMeshComponent 实例的句柄。 */
USTRUCT()
struct FWorldSliceTargetRef
{
	GENERATED_BODY()

	/** 关卡静态放置的宿主 Actor（经 NetGUID 稳定同步）。 */
	UPROPERTY()
	TObjectPtr<AActor> TargetActor = nullptr;

	/** 宿主 Actor 内的目标组件名。 */
	UPROPERTY()
	FName ComponentName = NAME_None;

	/** 当组件为 UInstancedStaticMeshComponent 时的实例索引；普通 StaticMeshComponent 为 INDEX_NONE。 */
	UPROPERTY()
	int32 InstanceIndex = INDEX_NONE;

	bool IsValid() const
	{
		return TargetActor != nullptr && !ComponentName.IsNone();
	}

	bool operator==(const FWorldSliceTargetRef& Other) const
	{
		return TargetActor == Other.TargetActor
			&& ComponentName == Other.ComponentName
			&& InstanceIndex == Other.InstanceIndex;
	}
};

/** 全局破坏管理器复制的单条确定性世界破坏事件记录。 */
USTRUCT()
struct FWorldDestructionEventRecord : public FFastArraySerializerItem
{
	GENERATED_BODY()

	/** 全局单调递增事件序号。 */
	UPROPERTY()
	int32 EventId = 0;

	/** 事件类型（隐藏原物 / 摩天楼塔体坍塌 / 轻小劈砍 / 地表斩痕）。 */
	UPROPERTY()
	EWorldDestructionEventType EventType = EWorldDestructionEventType::SurfaceScar;

	/** 受影响的世界目标句柄（SurfaceScar 类型可为空）。 */
	UPROPERTY()
	FWorldSliceTargetRef TargetRef;

	/** 世界空间基准位置（切面原点或斩痕中心）。 */
	UPROPERTY()
	FVector_NetQuantize10 WorldLocation = FVector::ZeroVector;

	/** 世界空间切面单位法线或斩痕表面法线。 */
	UPROPERTY()
	FVector_NetQuantizeNormal WorldNormal = FVector::UpVector;

	/** 世界空间推进方向或斩痕延伸主轴。 */
	UPROPERTY()
	FVector_NetQuantizeNormal WorldForward = FVector::ForwardVector;

	/** 附加标量 0（例如斩痕长度 cm 或刀面滑落速度 cm/s）。 */
	UPROPERTY()
	uint16 Param0 = 0;

	/** 附加标量 1（例如斩痕宽度 cm 或刀面分离速度 cm/s）。 */
	UPROPERTY()
	uint16 Param1 = 0;

	UE_API void PostReplicatedAdd(const FWorldDestructionLog& InArraySerializer);
	UE_API void PostReplicatedChange(const FWorldDestructionLog& InArraySerializer);
};

/** 全局世界破坏日志增量网络同步容器，单 Manager 即可驱动整张大型城市地图。 */
USTRUCT()
struct FWorldDestructionLog : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FWorldDestructionEventRecord> Items;

	UPROPERTY(NotReplicated)
	TWeakObjectPtr<ASliceableWorldDestructionManager> OwnerManager;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FWorldDestructionEventRecord, FWorldDestructionLog>(Items, DeltaParms, *this);
	}
};

template <>
struct TStructOpsTypeTraits<FWorldDestructionLog> : public TStructOpsTypeTraitsBase2<FWorldDestructionLog>
{
	enum
	{
		WithNetDeltaSerializer = true
	};
};

#undef UE_API
