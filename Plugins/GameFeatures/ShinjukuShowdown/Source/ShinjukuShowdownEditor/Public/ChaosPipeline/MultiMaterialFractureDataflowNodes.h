#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowSelection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "MultiMaterialFractureDataflowNodes.generated.h"

#define UE_API SHINJUKUSHOWDOWNEDITOR_API

class UMaterialInterface;

/** 混合多材质切割管线支持的单材质破碎算法样式。 */
UENUM(BlueprintType)
enum class EChaosFractureMaterialPattern : uint8
{
	/** 均匀 3D Voronoi 块状破碎（混凝土、砖石、岩体）。 */
	UniformVoronoi,
	/** 沿主轴拉伸的细长木条/纤维片状切割（木梁、木板、日式屋檐）。 */
	WoodSplinter,
	/** 径向中心发散切割（玻璃幕墙、脆性饰板）。 */
	RadialShatter,
	/** 规则砌块/砖墙切割（砖砌外墙、方块幕墙）。 */
	BrickGrid
};

/** 单个 Fracture_Type 材质类别对应的差异化切割参数预设。 */
USTRUCT(BlueprintType)
struct FChaosFractureMaterialPreset
{
	GENERATED_BODY()

	/** 对应的 Fracture_Type 离散标识（与额外 UV 通道解码出的 ID 匹配）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Preset", meta = (ClampMin = "0"))
	int32 FractureTypeId = 0;

	/** 该材质使用的切割算法样式。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Preset")
	EChaosFractureMaterialPattern Pattern = EChaosFractureMaterialPattern::UniformVoronoi;

	/** 该材质分组的目标碎块数量（UniformVoronoi/RadialShatter 对应站点或径向环片数）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Preset", meta = (ClampMin = "2", ClampMax = "500"))
	int32 SiteCount = 24;

	/** 断面位移噪音振幅（cm），0 表示平整切面（适合玻璃/金属）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Noise", meta = (ClampMin = "0.0", ClampMax = "50.0"))
	float NoiseAmplitude = 3.0f;

	/** 断面噪音频率。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Noise", meta = (ClampMin = "0.001", ClampMax = "10.0"))
	float NoiseFrequency = 0.1f;

	/** 断面噪音分形层数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Noise", meta = (ClampMin = "1", ClampMax = "8"))
	int32 OctaveNumber = 4;

	/** 断面噪音点采样间距（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Noise", meta = (ClampMin = "1.0", ClampMax = "200.0"))
	float PointSpacing = 25.0f;

	/** WoodSplinter 样式下的木纹主拉伸方向（组件局部空间）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wood")
	FVector WoodStretchAxis = FVector::ForwardVector;

	/** WoodSplinter 样式下沿主轴方向的拉伸比例（越大木条越细长）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wood", meta = (ClampMin = "1.0", ClampMax = "20.0"))
	float WoodStretchScale = 4.0f;

	/** BrickGrid 样式下的单块砖长度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brick", meta = (ClampMin = "5.0"))
	float BrickLength = 120.0f;

	/** BrickGrid 样式下的单块砖高度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brick", meta = (ClampMin = "5.0"))
	float BrickHeight = 60.0f;

	/** BrickGrid 样式下的单块砖深度（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Brick", meta = (ClampMin = "5.0"))
	float BrickDepth = 60.0f;

	/** 该材质分组生成的内部断面专属材质；留空时回退至节点默认断面材质。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Material")
	TObjectPtr<UMaterialInterface> InternalMaterial;
};

/** 混合多材质切割无状态核心算法辅助，供 Dataflow 节点与自动化单元测试共享。 */
struct FChaosMultiMaterialFractureCore
{
	static UE_API const FName FractureTypeAttributeName;

	/**
	 * 从 Collection 指定额外 UV 通道解码每个面/拓扑组件的 Fracture_Type，
	 * 将不同 Fracture_Type 的拓扑面拆分为独立一级几何节点并写入 FractureType 属性。
	 *
	 * @param InOutCollection 待处理的 GeometryCollection 管理数组集合
	 * @param SourceUVChannel 额外 UV 通道索引（< 0 表示自动取最后一层 UV 通道）
	 * @param FractureTypeBucketCount 归一化 [0, 1) UV 区间对应的离散材质桶数
	 * @param bFallbackToMaterialIndex 当 UV 通道不足 2 层或无有效区分时，是否回退按 MaterialID 分组
	 * @param bRemoveSourceUVChannel 解析完成后是否立即删除该临时额外 UV 通道
	 * @param OutUniqueTypes 输出解析出的唯一 Fracture_Type 升序列表
	 * @return 输出拆分后具备 FractureType 属性的 Transform 数量
	 */
	static UE_API int32 ExtractFractureTypesAndSplitTopology(
		FManagedArrayCollection& InOutCollection,
		int32 SourceUVChannel,
		int32 FractureTypeBucketCount,
		bool bFallbackToMaterialIndex,
		bool bRemoveSourceUVChannel,
		TArray<int32>& OutUniqueTypes);

	/**
	 * 按 TransformGroup 上的 FractureType 属性，对不同材质拓扑组分别执行差异化切割算法、
	 * 断面噪音参数与专属内部断面材质赋值，最终合并回同一张单层一级 Collection。
	 */
	static UE_API int32 ExecuteMultiMaterialFracture(
		FManagedArrayCollection& InOutCollection,
		TArray<TObjectPtr<UMaterialInterface>>& InOutMaterials,
		TConstArrayView<FChaosFractureMaterialPreset> Presets,
		UMaterialInterface* DefaultInternalMaterial,
		int32 RandomSeed,
		bool bRemoveSourceUVChannel,
		int32 SourceUVChannelToRemove);
};

/**
 * Dataflow 节点：从额外 UV 通道解析 Fracture_Type 并按材质拓扑拆分几何组。
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FExtractFractureTypeFromUVDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FExtractFractureTypeFromUVDataflowNode, "ExtractFractureTypeFromUV", "GeometryCollection|Fracture", "")

public:
	UE_API FExtractFractureTypeFromUVDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection", DataflowIntrinsic))
	FManagedArrayCollection Collection;

	/** 读取材质类型标记的额外 UV 通道索引；-1 表示自动取最高编号的 UV 通道。 */
	UPROPERTY(EditAnywhere, Category = "UV Mapping", meta = (DataflowInput, ClampMin = "-1", ClampMax = "7"))
	int32 SourceUVChannel = -1;

	/** [0, 1) 归一化 UV 编码时的离散材质类型桶数。 */
	UPROPERTY(EditAnywhere, Category = "UV Mapping", meta = (DataflowInput, ClampMin = "1", ClampMax = "32"))
	int32 FractureTypeBucketCount = 8;

	/** 当源网格只有单一 UV 通道（无额外标记通道）时，自动回退按原始 MaterialID 分组。 */
	UPROPERTY(EditAnywhere, Category = "UV Mapping")
	bool bFallbackToMaterialIndex = true;

	/** 解析完 FractureType 属性后是否立即删除临时额外 UV 通道。 */
	UPROPERTY(EditAnywhere, Category = "UV Mapping")
	bool bRemoveSourceUVChannel = true;

	/** 输出解析出的唯一 Fracture_Type ID 列表。 */
	UPROPERTY(meta = (DataflowOutput))
	TArray<int32> DetectedFractureTypes;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

/**
 * Dataflow 节点：按 FractureType 属性对同一建筑的多材质区域分别执行差异化切割与断面材质赋值。
 */
USTRUCT(meta = (DataflowGeometryCollection))
struct FMultiMaterialFractureDataflowNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FMultiMaterialFractureDataflowNode, "MultiMaterialFracture", "GeometryCollection|Fracture", "")

public:
	UE_API FMultiMaterialFractureDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collection", DataflowIntrinsic))
	FManagedArrayCollection Collection;

	/** 材质槽数组，节点会将各材质组专属的内部断面材质去重并追加到此数组。 */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Materials"))
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	/** 按 FractureTypeId 匹配的差异化切割预设列表。 */
	UPROPERTY(EditAnywhere, Category = "MultiMaterialFracture")
	TArray<FChaosFractureMaterialPreset> MaterialPresets;

	/** 当预设未单独指定内部断面材质时使用的默认内部断面材质。 */
	UPROPERTY(EditAnywhere, Category = "MultiMaterialFracture", meta = (DataflowInput))
	TObjectPtr<UMaterialInterface> DefaultInternalMaterial;

	/** 随机数种子，保证同参数每次评估拓扑完全可复现。 */
	UPROPERTY(EditAnywhere, Category = "MultiMaterialFracture", meta = (DataflowInput))
	int32 RandomSeed = 42;

	/** 若前置节点尚未移除临时 UV，可在此节点切割完成后一并清理。 */
	UPROPERTY(EditAnywhere, Category = "UV Cleanup")
	bool bRemoveExtraUVChannelAfterFracture = false;

	/** 待清理的临时 UV 通道索引；-1 表示移除最后一层 UV（仅在总层数 > 1 时生效）。 */
	UPROPERTY(EditAnywhere, Category = "UV Cleanup", meta = (EditCondition = "bRemoveExtraUVChannelAfterFracture", ClampMin = "-1", ClampMax = "7"))
	int32 ExtraUVChannelIndex = -1;

	/** 输出本次生成的一级破碎块总数。 */
	UPROPERTY(meta = (DataflowOutput))
	int32 TotalFracturedPieces = 0;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

namespace UE::ShinjukuShowdown::Dataflow
{
	/** 向 UE Dataflow 节点工厂注册混合多材质切割相关节点。 */
	UE_API void RegisterMultiMaterialFractureNodes();
}

#undef UE_API
