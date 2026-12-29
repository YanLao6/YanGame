#pragma once

#include "CoreMinimal.h"
#include "ChaosPipeline/StaticMeshManifoldAnalyzer.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "ChaosFracturePipelineLibrary.generated.h"

#define UE_API SHINJUKUSHOWDOWNEDITOR_API

class UStaticMesh;
struct FManagedArrayCollection;

/**
 * Chaos 破坏生产管线编辑器工具库。
 *
 * 提供流形几何合规审计、批量目录扫描以及在 StaticMesh 额外 UV 通道写入/读取 Fracture_Type 标记的通用入口。
 */
UCLASS(MinimalAPI)
class UChaosFracturePipelineLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 对单个 StaticMesh 执行流形拓扑合规性审计。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|ChaosPipeline")
	static UE_API FStaticMeshManifoldAuditReport AuditStaticMeshManifold(
		UStaticMesh* StaticMesh,
		int32 LODIndex = 0);

	/**
	 * 将材质槽索引到 Fracture_Type ID 的映射写入 StaticMesh LOD0 的指定额外 UV 通道。
	 *
	 * 编码约定：U = (FractureTypeId + 0.5f) / Max(1, FractureTypeBucketCount)，V = 0.5f；
	 * 与 FExtractFractureTypeFromUVDataflowNode 解码规则严格互逆，同时兼容 Blender/Houdini 按离散区间或整值写入的 UV。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|ChaosPipeline")
	static UE_API bool WriteFractureTypeToStaticMeshUV(
		UStaticMesh* StaticMesh,
		int32 TargetUVChannel,
		const TMap<int32, int32>& MaterialIndexToFractureType,
		int32 FractureTypeBucketCount = 8,
		int32 DefaultFractureType = 0);

	/** 将指定的 Fracture_Type 编码为 UV.x 坐标值（归一化桶中心编码）。 */
	static UE_API float EncodeFractureTypeToU(int32 FractureTypeId, int32 FractureTypeBucketCount = 8);

	/** 从额外 UV.x 解码出离散的 Fracture_Type ID（同时兼容 [0, 1) 归一化桶编码与 >= 1.0 的直接整数编码）。 */
	static UE_API int32 DecodeFractureTypeFromU(float UValue, int32 FractureTypeBucketCount = 8);
};

#undef UE_API
