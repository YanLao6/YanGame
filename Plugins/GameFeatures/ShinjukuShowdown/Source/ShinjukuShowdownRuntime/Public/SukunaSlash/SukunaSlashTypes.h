#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/NetSerialization.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "PhysicsEngine/AggregateGeom.h"

#include "SukunaSlashTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class ASliceableBuildingActor;
struct FSliceOperationLog;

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

#undef UE_API
