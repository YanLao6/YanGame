#pragma once

#include "CoreMinimal.h"

#include "StaticMeshManifoldAnalyzer.generated.h"

#define UE_API SHINJUKUSHOWDOWNEDITOR_API

class UStaticMesh;
struct FMeshDescription;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

/**
 * 静态模型 Chaos 切割前的流形拓扑合规性审计报告。
 *
 * 精准统计五类常见非流形/切割失败几何缺陷以及退化三角形：
 * T 型非流形边、非封闭开放边、内部多余/重复面、反向法线相邻边、共顶点分离面（领结顶点）与退化面。
 */
USTRUCT(BlueprintType)
struct FStaticMeshManifoldAuditReport
{
	GENERATED_BODY()

	/** 参与分析的总顶点数（空间焊接前原始顶点或传入顶点数）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 VertexCount = 0;

	/** 参与分析的总三角形数。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 TriangleCount = 0;

	/** T 型几何边数量（被 3 个及以上三角形共享的无向边）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 TTypeNonManifoldEdgeCount = 0;

	/** 非封闭几何开放边数量（仅属于 1 个三角形的边界边）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 OpenBoundaryEdgeCount = 0;

	/** 内部多余面与重复重合面数量（同一三顶点组重复出现，或边挂接在 T 型内部隔断上的多余面）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 InternalFaceCount = 0;

	/** 相反法线相邻边数量（恰好由 2 个三角形共享，但两面沿该边绕序同向导致法线翻反的边）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 InconsistentOrientationEdgeCount = 0;

	/** 共顶点分离面数量（同一焊接顶点邻接的三角形无法经由共享边连通为单一扇面的领结型非流形顶点）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 BowtieNonManifoldVertexCount = 0;

	/** 零面积或三顶点重合的退化三角形数量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	int32 DegenerateTriangleCount = 0;

	/** true 表示网格满足封闭流形要求，可安全送入 Chaos / Dataflow 破碎切割。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	bool bIsFractureReady = false;

	/** 人类可读的汇总诊断文本。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	FString Summary;

	/** 逐项具体缺陷说明列表。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ChaosPipeline|Manifold")
	TArray<FString> ErrorMessages;

	/** 返回检出的全部缺陷计数总和。 */
	int32 GetTotalIssueCount() const
	{
		return TTypeNonManifoldEdgeCount
			+ OpenBoundaryEdgeCount
			+ InternalFaceCount
			+ InconsistentOrientationEdgeCount
			+ BowtieNonManifoldVertexCount
			+ DegenerateTriangleCount;
	}
};

/**
 * 纯 C++ 静态模型流形几何合规性分析器。
 *
 * 直接基于空间焊接后的顶点-边-面邻接表检测拓扑缺陷，
 * 避免 FDynamicMesh3 自动拆分非流形边时掩盖原始 T 型边与重合面问题。
 */
class FStaticMeshManifoldAnalyzer
{
public:
	/** 直接分析任意顶点与三角形索引列表（可用于离线工具与单元测试程序化缺陷网格）。 */
	static UE_API FStaticMeshManifoldAuditReport AnalyzeTriangleSoup(
		TConstArrayView<FVector3d> Vertices,
		TConstArrayView<FIntVector> Triangles,
		double PositionWeldToleranceCm = 1.0e-3);

	/** 分析 FMeshDescription 拓扑流形合规性。 */
	static UE_API FStaticMeshManifoldAuditReport AnalyzeMeshDescription(
		const FMeshDescription& MeshDescription,
		double PositionWeldToleranceCm = 1.0e-3);

	/** 分析 FDynamicMesh3 拓扑流形合规性。 */
	static UE_API FStaticMeshManifoldAuditReport AnalyzeDynamicMesh(
		const UE::Geometry::FDynamicMesh3& Mesh,
		double PositionWeldToleranceCm = 1.0e-3);

	/** 分析 UStaticMesh 指定 LOD 的源 MeshDescription（或回退到 RenderData 索引缓冲）的流形合规性。 */
	static UE_API FStaticMeshManifoldAuditReport AnalyzeStaticMesh(
		const UStaticMesh* StaticMesh,
		int32 LODIndex = 0,
		double PositionWeldToleranceCm = 1.0e-3);
};

#undef UE_API
