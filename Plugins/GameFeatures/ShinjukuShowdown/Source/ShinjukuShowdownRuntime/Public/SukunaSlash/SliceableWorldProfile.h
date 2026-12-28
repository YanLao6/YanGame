#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SliceableWorldProfile.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInterface;
class USliceableBuildingProfile;
class UStaticMesh;

/** 单条大地图网格分级匹配规则，支持精确资产引用或资产/组件名子串匹配。 */
USTRUCT(BlueprintType)
struct FSliceWorldAssetRule
{
	GENERATED_BODY()

	/** 精确匹配的静态网格资产（优先于关键词匹配）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	TSoftObjectPtr<UStaticMesh> ExactStaticMesh;

	/** 静态网格名称、组件名或宿主 Actor 名称包含该子串时生效（不区分大小写）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	FString NameContains;

	/** 命中该规则后分配的破坏层级。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	ESliceSurfaceTier Tier = ESliceSurfaceTier::Tier4_SurfaceScar;

	/** 可选的专属建筑切割配置覆写（留空时回退至对应 Tier 默认配置）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	TObjectPtr<USliceableBuildingProfile> BuildingProfileOverride;
};

/**
 * 大地图全场景宿傩斩击分层破坏配置资产。
 *
 * 将任意城市场景的资产分级映射、普通斩击尺寸护栏、特殊技能摩天楼坍塌演出参数、
 * 轻小街具劈砍参数、斩痕 Decal 材质与全局物理/实体化预算全部收口至数据驱动，C++ 零硬编码路径。
 */
UCLASS(BlueprintType, Const, MinimalAPI)
class USliceableWorldProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 按顺序求值的场景资产分类规则；精确网格匹配优先于名称关键词匹配。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Classification")
	TArray<FSliceWorldAssetRule> AssetRules;

	/** 未命中任何显式规则时使用的默认兜底破坏层级。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Classification")
	ESliceSurfaceTier DefaultFallbackTier = ESliceSurfaceTier::Tier4_SurfaceScar;

	/** Tier 1 按需实体化切割默认使用的建筑配置资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier1")
	TObjectPtr<USliceableBuildingProfile> Tier1BuildingProfile;

	/** 普通斩击允许按需实体化切割的单物体世界包围盒最大单边尺寸（cm，全长）；超限物体跳过网格试切并直接留斩痕贴图。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier1", meta = (ForceUnits = cm, ClampMin = "100.0"))
	float MaxSliceableTargetSizeCm = 1200.0f;

	/** Tier 2 摩天楼在特殊技能断塌时切口断面盖板使用的建筑配置资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier2")
	TObjectPtr<USliceableBuildingProfile> Tier2BuildingProfile;

	/** 摩天楼上层塔体切开后的居合停顿时长（s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier2", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "0.5"))
	float SkyscraperSlideDelaySeconds = 0.12f;

	/** 摩天楼上层塔体沿切面滑移的初始剪切速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier2", meta = (ClampMin = "50.0"))
	float SkyscraperCollapseSlideSpeed = 380.0f;

	/** 摩天楼上层塔体滑落倾覆的重力加速度（cm/s²）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier2", meta = (ClampMin = "50.0"))
	float SkyscraperCollapseGravity = 680.0f;

	/** 摩天楼上层塔体倾倒落地后开始下沉消融的持续总时长（s），避免永久堵死 PVP 主战道。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier2", meta = (ForceUnits = s, ClampMin = "2.0"))
	float SkyscraperCollapseLifeSpanSeconds = 11.0f;

	/** 摩天楼塔楼列判定水平投影重叠时的内缩安全边距（cm），避免波及相邻独立双塔。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier2", meta = (ForceUnits = cm, ClampMin = "0.0"))
	float SkyscraperColumnFootprintInsetCm = 120.0f;

	/** Tier 3 轻小街具与树木飞散半截的初速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier3", meta = (ClampMin = "50.0"))
	float CosmeticPropScatterSpeed = 320.0f;

	/** Tier 3 飞散半截的重力加速度（cm/s²）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier3", meta = (ClampMin = "50.0"))
	float CosmeticPropGravity = 980.0f;

	/** Tier 3 飞散半截的存活时长（s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier3", meta = (ForceUnits = s, ClampMin = "0.5"))
	float CosmeticPropFlyingLifeSpanSeconds = 3.2f;

	/** Tier 3 留在原地的断桩最大池化数量，超限时淘汰最早产生的残桩。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier3", meta = (ClampMin = "8", ClampMax = "512"))
	int32 MaxActiveCosmeticStumps = 160;

	/** Tier 3 同时活跃飞散表现件上限。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier3", meta = (ClampMin = "8", ClampMax = "256"))
	int32 MaxActiveCosmeticFlyingPieces = 96;

	/** Tier 4 不可切地面、道路与未切穿墙面留下的持久化宿傩斩痕 Decal 材质。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier4")
	TObjectPtr<UMaterialInterface> SlashScarDecalMaterial;

	/** 全图同时留存的宿傩斩痕 Decal 上限，采用环形缓冲循环复用。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier4", meta = (ClampMin = "8", ClampMax = "512"))
	int32 MaxActiveSlashScars = 128;

	/** 单条斩痕默认宽度（cm，垂直于刀锋方向）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier4", meta = (ForceUnits = cm, ClampMin = "5.0"))
	float DefaultScarWidthCm = 42.0f;

	/** 单条斩痕投射深度（cm，确保贴合微起伏路面与斜面墙体）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Tier4", meta = (ForceUnits = cm, ClampMin = "10.0"))
	float DefaultScarProjectionDepthCm = 90.0f;

	/** 全图所有按需实体化建筑共享的活跃 Interactive 刚体总上限；超限时全局淘汰最老动态块。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Budget", meta = (ClampMin = "4", ClampMax = "128"))
	int32 GlobalMaxActiveDynamicPieces = 36;

	/** 全图同时存在的最大按需实体化 ASliceableBuildingActor 上限。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Budget", meta = (ClampMin = "4", ClampMax = "256"))
	int32 GlobalMaxPromotedBuildings = 64;

	/**
	 * 根据目标静态网格、组件名与宿主 Actor 名解析对应的破坏层级及可选配置覆写。
	 */
	UE_API ESliceSurfaceTier ResolveSurfaceTier(
		const UStaticMesh* StaticMesh,
		FName ComponentName,
		const FString& OwnerActorName,
		const USliceableBuildingProfile*& OutProfileOverride) const;

	/**
	 * 判断给定世界包围盒是否在当前斩击允许按需实体化切割的单物体尺寸上限之内。
	 */
	UE_API bool IsTargetBoundsWithinSliceSizeLimit(
		const FBox& TargetWorldBounds,
		const FWorldBoundedSlash& WorldSlash) const;
};

#undef UE_API
