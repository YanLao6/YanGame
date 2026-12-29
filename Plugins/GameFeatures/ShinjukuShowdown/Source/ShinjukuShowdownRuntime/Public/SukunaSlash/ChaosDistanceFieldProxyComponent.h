#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "InstanceDataTypes.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "ChaosDistanceFieldProxyComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UChaosDistanceFieldProxyDataAsset;
class UGeometryCollection;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;

/**
 * 逐一级碎块的隐藏静态网格距离场代理组件。
 *
 * 为无法生成 Mesh Distance Field 的 GeometryCollection 在底层维护一组完全隐藏主 Pass 渲染、无碰撞、无阴影、
 * 但同时开启 DistanceFieldLighting 与 AffectIndirectLightingWhileHidden 的 UInstancedStaticMeshComponent 实例：
 * - 平时静止状态下完全关闭 Tick（零 CPU 开销），持续向 Lumen 间接光照与 Niagara GPU 全局距离场提供建筑 SDF；
 * - 当一级碎块被切开脱离或破碎移除时，按 TransformIndex 精准隐藏/更新对应实例，双端本地确定性同步且零额外网络带宽。
 */
UCLASS(ClassGroup = (Chaos), meta = (BlueprintSpawnableComponent), MinimalAPI)
class UChaosDistanceFieldProxyComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UE_API UChaosDistanceFieldProxyComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/**
	 * 从 GeometryCollection 静态资产提取全部有效一级叶碎块的组件局部空间包围盒。
	 * 自动兼容未 Strip 时的 GeometryGroup::BoundingBox 与开启 bStripOnCook 后的 TransformGroup::BoundingBox。
	 */
	static UE_API void ExtractLeafChunkLocalBoxes(
		const UGeometryCollection* RestCollection,
		float MinExtentCm,
		TArray<TPair<int32, FBox>>& OutLeafBoxes);

	/**
	 * 依据 RestCollection 与共享单位盒网格（及可选逐块定制 DataAsset）重建隐藏距离场代理实例池。
	 *
	 * @param RestCollection 目标 GeometryCollection 资产
	 * @param DefaultUnitBoxMesh 默认单位立方体静态网格（100 cm 边长，开启 Mesh Distance Field）
	 * @param ProxyDataAsset 可选逐块代理网格与近似反射材质覆写资产
	 * @param DefaultMaterialOverride 可选回退近似表面材质（用于 Lumen Surface Cache 采样）
	 * @param MinChunkExtentCm 过滤过小碎粒的最短维度阈值（cm）
	 * @param SyncMode 脱离碎块的距离场同步策略
	 * @return 成功创建的隐藏距离场代理实例总数
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|DistanceField")
	UE_API int32 RebuildFromRestCollection(
		const UGeometryCollection* RestCollection,
		UStaticMesh* DefaultUnitBoxMesh,
		const UChaosDistanceFieldProxyDataAsset* ProxyDataAsset = nullptr,
		UMaterialInterface* DefaultMaterialOverride = nullptr,
		float MinChunkExtentCm = 20.0f,
		EChaosDistanceFieldSyncMode SyncMode = EChaosDistanceFieldSyncMode::HideOnDetach);

	/** 通知一组一级碎块已脱离原始静止结构，依据 SyncMode 隐藏对应隐藏距离场代理实例。 */
	UE_API void NotifyChunksDetached(TConstArrayView<int32> TransformIndices);

	/** 通知单个一级碎块已脱离或破碎。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|DistanceField")
	UE_API void NotifyChunkDetached(int32 TransformIndex);

	/** 在 TrackWhileMoving 模式下更新指定动态碎块的组件局部空间代理变换。 */
	UE_API bool UpdateDetachedChunkTransform(int32 TransformIndex, const FTransform& ComponentRelativeTransform);

	/** 清空并销毁全部内部代理实例组件。 */
	UE_API void ClearProxies();

	/** 返回当前仍处于活跃态（未隐藏）的代理实例数量。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash|DistanceField")
	int32 GetActiveProxyInstanceCount() const
	{
		return ActiveProxyInstanceCount;
	}

	/** 返回本组件注册管理的总碎块代理数量。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash|DistanceField")
	int32 GetRegisteredChunkCount() const
	{
		return ChunkBindings.Num();
	}

	/** 查询指定一级碎块对应的距离场代理当前是否仍处于活跃态。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash|DistanceField")
	UE_API bool IsChunkProxyActive(int32 TransformIndex) const;

	/** 返回主隐藏距离场实例组件（供诊断与自动化测试校验渲染与距离场标志）。 */
	UE_API UInstancedStaticMeshComponent* GetPrimaryProxyISMComponent() const;

private:
	struct FChunkProxyBinding
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> ISMComponent;
		FPrimitiveInstanceId InstanceId;
		FTransform InitialLocalTransform = FTransform::Identity;
		bool bActive = true;
	};

	// 为指定网格与材质组合查找或创建配置好隐藏距离场标志的内部 ISM 组件
	UInstancedStaticMeshComponent* FindOrCreateProxyISM(UStaticMesh* ProxyMesh, UMaterialInterface* MaterialOverride);

	// 统一为代理 ISM 写入隐藏主通道但保留 Lumen 与全局距离场贡献的渲染标志
	static void ConfigureHiddenDistanceFieldISM(UInstancedStaticMeshComponent* ISMComp);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> ProxyISMComponents;

	TMap<int32, FChunkProxyBinding> ChunkBindings;
	EChaosDistanceFieldSyncMode CurrentSyncMode = EChaosDistanceFieldSyncMode::HideOnDetach;
	int32 ActiveProxyInstanceCount = 0;
};

#undef UE_API
