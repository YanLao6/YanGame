#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "ChaosDistanceFieldProxyDataAsset.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInterface;
class UStaticMesh;

/** 单个一级 Chaos 碎块对应的隐藏辅助距离场静态网格映射项。 */
USTRUCT(BlueprintType)
struct FChaosChunkDistanceFieldProxyEntry
{
	GENERATED_BODY()

	/** 对应 RestCollection 中 TransformGroup 的碎块索引。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField", meta = (ClampMin = "0"))
	int32 TransformIndex = INDEX_NONE;

	/** 该碎块专属的简化静态网格（开启 Mesh Distance Field）；留空时回退至默认共享单位盒代理网格。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	TObjectPtr<UStaticMesh> ProxyMesh;

	/** 代理网格相对于 GeometryCollection 组件局部空间的变换。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	FTransform LocalTransform = FTransform::Identity;

	/** 供 Lumen Surface Cache 采样的近似颜色材质覆写（可选）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	TObjectPtr<UMaterialInterface> MaterialOverride;
};

/**
 * 可选的逐资产辅助距离场静态网格配置资产。
 *
 * 普通可破坏物无需手动制作本资产，运行时会自动按 RestCollection 一级碎块局部包围盒实例化共享单位盒代理；
 * 仅当重点英雄建筑需要不规则逐块简化代理网格或专属 Lumen Surface Cache 反射颜色时配置并绑定至 AChaosDestructibleActor。
 */
UCLASS(BlueprintType, Const, MinimalAPI)
class UChaosDistanceFieldProxyDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 逐一级碎块的距离场静态网格映射列表。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	TArray<FChaosChunkDistanceFieldProxyEntry> ChunkProxyEntries;

	/** 所有未指定单独材质的代理实例共用的默认近似材质（供 Lumen Surface Cache 采样）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	TObjectPtr<UMaterialInterface> DefaultMaterialOverride;
};

#undef UE_API
