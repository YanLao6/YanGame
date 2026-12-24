#pragma once

#include "CoreMinimal.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UStaticMesh;

/**
 * 纯几何有界切割与凸包求解器。
 *
 * 所有方法均无 UWorld / AActor 状态依赖且线程安全，可直接投递至后台工作线程执行，
 * 并保证服务端与客户端在相同量化输入下产出完全一致的拓扑、排序、分级与地基锚定结果。
 */
class FMeshSliceSolver
{
public:
	/** 生成一个中心在原点、指定半尺寸的封闭流形长方体网格，附带法线、UV 与材质属性。 */
	static UE_API void BuildBoxMesh(const FVector& HalfExtents, int32 MaterialID, UE::Geometry::FDynamicMesh3& OutMesh);

	/**
	 * 从已启用 CPU 访问的 StaticMesh RenderData 提取拓扑焊合的封闭动态网格。
	 *
	 * 合并硬边/UV 接缝处的共位置顶点以保证流形连通性，同时通过 Overlay 完整保留法线、UV 与材质槽 ID。
	 */
	static UE_API bool BuildDynamicMeshFromStaticMesh(const UStaticMesh& StaticMesh, UE::Geometry::FDynamicMesh3& OutMesh);

	/** 将世界空间有界斩击参数变换至目标块局部空间，并就地量化为与网络复制一致的确定性值。 */
	static UE_API bool TransformWorldSlashToLocalRequest(const FWorldBoundedSlash& WorldSlash, const FTransform& PieceWorldTransform, FBoundedSliceRequest& OutLocalRequest);

	/** 计算封闭（或近似封闭）网格的有符号体积与局部轴对齐包围盒。 */
	static UE_API void ComputeMeshMetrics(const UE::Geometry::FDynamicMesh3& Mesh, double& OutVolumeCm3, FVector& OutBoundsMin, FVector& OutBoundsMax);

	/** 为单个子块网格构建低面数简化凸包，用于 Chaos 刚体碰撞。 */
	static UE_API bool BuildConvexCollisionForMesh(const UE::Geometry::FDynamicMesh3& Mesh, int32 TargetFaceCount, double MinDimensionCm, FKAggregateGeom& OutAggGeom);

	/**
	 * 对源网格副本执行有界平面切割、未切穿检测、半裂口自动愈合、平面封口、大小分级、地基锚定裁决与确定性排序。
	 *
	 * 若刀面未将网格切出至少两个有效独立封闭块，或锚定源块切分后不存在脱离地基的子块，
	 * 则返回 false 且清空 OutResults，表示本次切割完全无效。
	 *
	 * @param SourceMesh 源块局部空间封闭网格（只读，不会被修改）
	 * @param SourceGeneration 源块当前递归代数（整栋原始建筑为 0）
	 * @param bSourceIsAnchored 源块当前是否锚定在地基上
	 * @param AnchorPlaneZ 源块局部空间的地基基准底面 Z 坐标
	 * @param ReferenceBaseAreaCm2 原始整栋建筑的底面投影参考面积（cm²），用于锚定占比判定
	 * @param Request 源块局部空间量化有界切割请求
	 * @param Config 求解器阈值与凸包配置
	 * @param OutResults 按确定性顺序排列的有效子块结果数组；仅返回 true 时保证 Num() >= 2
	 * @return true 表示有效切离；false 表示不能切除出去、完全无效
	 */
	static UE_API bool ExecuteBoundedSlice(
		const UE::Geometry::FDynamicMesh3& SourceMesh,
		int32 SourceGeneration,
		bool bSourceIsAnchored,
		double AnchorPlaneZ,
		double ReferenceBaseAreaCm2,
		const FBoundedSliceRequest& Request,
		const FMeshSliceSolverConfig& Config,
		TArray<FSlicedPieceResult>& OutResults);
};

#undef UE_API
