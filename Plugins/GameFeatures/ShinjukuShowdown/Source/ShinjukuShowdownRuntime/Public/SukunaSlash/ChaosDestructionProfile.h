#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"

#include "ChaosDestructionProfile.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInterface;

/**
 * 宿傩 Chaos 破坏系统全局配置数据资产。
 *
 * 集中管理窄缝物理场厚度、蓄力断裂应力区间、碎块喷出速度、特殊技能断楼应力倍率
 * 以及静态表面斩痕 Decal 材质与对象池上限，C++ 零硬编码资产路径。
 */
UCLASS(BlueprintType, Const, MinimalAPI)
class UChaosDestructionProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 普通窄刃斩击定向盒场沿切面法线方向的厚度（cm），控制在 35~65 cm 可在墙体上轰出清晰窄缝。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ForceUnits = cm, ClampMin = "10.0", ClampMax = "400.0"))
	float DefaultBladeThicknessCm = 55.0f;

	/** 轻点未蓄力时施加于刀线窄带内的外部断裂应力（ExternalClusterStrain）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ClampMin = "100.0"))
	float MinExternalStrain = 2500.0f;

	/** 满蓄力时施加于刀线窄带内的外部断裂应力（ExternalClusterStrain）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ClampMin = "100.0"))
	float MaxExternalStrain = 12000.0f;

	/** 射线直接命中单个碎块时施加定向局部应力的探测半径（cm），确保大尺寸墙块即便质心偏离薄盒也能精准碎裂。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ForceUnits = cm, ClampMin = "10.0"))
	float DirectHitStrainRadiusCm = 90.0f;

	/** 碎块局部包围盒核心缩放比例，用于定向薄盒与大型 Voronoi 碎块求交（越小切缝越窄、越大越不易漏切）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float ChunkCoreOverlapScale = 0.6f;

	/** 碎块断裂瞬间沿挥刀推进方向赋予的喷出速度倍率（叠加至 FWorldBoundedSlash::ShearSlideSpeed）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ClampMin = "0.0"))
	float ForwardEjectionMultiplier = 2.2f;

	/** 碎块断裂瞬间朝向入射表面外侧/法线方向的额外崩溅速度（cm/s），确保墙缝立刻清空显露深度。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ClampMin = "0.0"))
	float OutwardSplashSpeed = 280.0f;

	/** 碎块沿切面爆飞时附加的翻滚角速度（rad/s），增强碎片飞散层次感。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ChaosField", meta = (ClampMin = "0.0"))
	float DebrisTumbleSpeedRad = 3.5f;

	/** 切断集群连接边时，对有界刀面宽度与深度边界追加的容差（cm），避免紧贴刀缘的连接边漏切。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ConnectionCut", meta = (ForceUnits = cm, ClampMin = "0.0", ClampMax = "200.0"))
	float ConnectionCutEdgePaddingCm = 15.0f;

	/** 断连分裂出的完整动态集群沿切面推进方向获得的滑落速度倍率（乘以 FWorldBoundedSlash::ShearSlideSpeed）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ConnectionCut", meta = (ClampMin = "0.0", ClampMax = "5.0"))
	float SplitBlockShearMultiplier = 1.0f;

	/** 断连分裂出的完整动态集群附加的倾倒翻滚角速度（rad/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ConnectionCut", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float SplitBlockTumbleSpeedRad = 1.2f;

	/** 切开瞬间在刚分裂出的兄弟集群对之间启用切面滑离接触辅助的时长（秒）；0 表示关闭辅助。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ConnectionCut", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "5.0"))
	float SeamSlideAssistDuration = 0.85f;

	/** 切面滑离辅助期内，视为切面承托接触而非侧向 Voronoi 凸齿卡死的接触法线点积下限。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ConnectionCut", meta = (ClampMin = "0.0", ClampMax = "0.95"))
	float SeamSupportNormalMinDot = 0.25f;

	/** 特殊技能解锁摩天楼上层锚点并引发整段崩塌时的场厚度放大倍率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Skyscraper", meta = (ClampMin = "1.0", ClampMax = "10.0"))
	float SkyscraperCollapseThicknessMultiplier = 3.0f;

	/** 特殊技能触发摩天楼整段崩塌时的断裂应力倍率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Skyscraper", meta = (ClampMin = "1.0", ClampMax = "20.0"))
	float SkyscraperCollapseStrainMultiplier = 2.5f;

	/** 不可破坏静态地表/道路/桥梁留下的宿傩斩痕 Deferred Decal 材质。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Scar")
	TObjectPtr<UMaterialInterface> SlashScarDecalMaterial;

	/** 全图静态表面同时留存的宿傩斩痕 Decal 上限，采用环形缓冲循环复用。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Scar", meta = (ClampMin = "8", ClampMax = "512"))
	int32 MaxActiveSlashScars = 128;

	/** 静态表面单条斩痕默认宽度（cm，垂直于刀锋延伸方向）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Scar", meta = (ForceUnits = cm, ClampMin = "5.0"))
	float DefaultScarWidthCm = 46.0f;

	/** 静态表面单条斩痕投射深度（cm），贴合微起伏路面与斜面。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Scar", meta = (ForceUnits = cm, ClampMin = "10.0"))
	float DefaultScarProjectionDepthCm = 90.0f;

	/** 根据蓄力进度 [0, 1] 插值计算本次斩击的外部断裂应力。 */
	UE_API float EvaluateExternalStrain(float ChargeAlpha) const;
};

#undef UE_API
