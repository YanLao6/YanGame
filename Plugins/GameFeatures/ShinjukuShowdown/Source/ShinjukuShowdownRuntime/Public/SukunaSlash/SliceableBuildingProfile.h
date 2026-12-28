#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SliceableBuildingProfile.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInterface;
class UStaticMesh;

/**
 * 可斩击建筑的配置数据资产。
 *
 * 集中管理大小分级阈值、地基锚定高度、居合滑落延迟、断面材质、碎屑寿命及安全预算，
 * 避免在 C++ 中硬编码资产路径或数值。
 */
UCLASS(BlueprintType, Const, MinimalAPI)
class USliceableBuildingProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 保留碰撞与可继续被斩击资格的最小体积阈值（cm³）；默认约 0.6 m³。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Threshold", meta = (ClampMin = "1000.0"))
	double MinInteractiveVolumeCm3 = 600000.0;

	/** 保留碰撞与可继续被斩击资格的最小厚度阈值（cm，取包围盒最短边）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Threshold", meta = (ForceUnits = cm, ClampMin = "1.0"))
	double MinInteractiveThicknessCm = 35.0;

	/** 小于该体积的数值退化薄片直接丢弃，不视为有效分离块（cm³）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Threshold", meta = (ClampMin = "1.0"))
	double DegenerateVolumeCm3 = 2000.0;

	/** 允许递归再斩击的最大代数（整栋原始建筑为 0）；达到上限后新切块降级为 Debris。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Threshold", meta = (ClampMin = "1", ClampMax = "8"))
	int32 MaxSliceGeneration = 4;

	/** 原始建筑底部地基锚定高度（cm），位于局部 MinZ + AnchorHeightCm 之下的部分视为与地面连接。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Anchor", meta = (ForceUnits = cm, ClampMin = "1.0"))
	double AnchorHeightCm = 25.0;

	/** 子块保留锚定资格所需的最小底部投影面积占比（相对原建筑投影面积）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Anchor", meta = (ClampMin = "0.001", ClampMax = "0.5"))
	double MinAnchorContactRatio = 0.03;

	/** 源块处于地基锚定态时，要求至少切出一个脱离地基的子块才判定本次斩击有效。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Anchor")
	bool bRequireUnanchoredPieceFromAnchoredSource = true;

	/** 兼容带底面开口或细微非流形边的真实美术资产：仅封口切平面边界环并启用稳健体积估算。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Topology")
	bool bAllowOpenSourceMeshFallback = false;

	/** 切口新生成截面使用的材质；留空时复用建筑最后一个材质槽。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Visual")
	TObjectPtr<UMaterialInterface> CutCapMaterial;

	/** 截面平面 UV 世界平铺尺寸（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Visual", meta = (ForceUnits = cm, ClampMin = "10.0"))
	double CapUVWorldDimensionCm = 200.0;

	/** 刀光切痕出现到建筑块开始错位滑落之间的居合停顿时长（s），同时覆盖后台异步计算耗时。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Physics", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "0.5"))
	float SlideDelaySeconds = 0.08f;

	/** Interactive 大块刚体质量密度缩放系数（kg/m³，混凝土默认约 1800~2400）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Physics", meta = (ClampMin = "100.0"))
	float MassDensityKgPerCubicMeter = 1800.0f;

	/** 简化凸包最大目标面数，兼顾贴合精度与 Chaos 物理性能。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Physics", meta = (ClampMin = "8", ClampMax = "64"))
	int32 ConvexHullTargetFaceCount = 24;

	/** Debris 无碰撞小块在客户端的飞散存活时长（s），到期后销毁。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Debris", meta = (ForceUnits = s, ClampMin = "0.2"))
	float DebrisLifeSpanSeconds = 3.0f;

	/** Debris 无碰撞小块的视觉飞散重力加速度（cm/s²）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Debris", meta = (ClampMin = "0.0"))
	float DebrisGravityCmPerSec2 = 980.0f;

	/** Debris 无碰撞小块附加的额外向外飞散初速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Debris", meta = (ClampMin = "0.0"))
	float DebrisScatterSpeed = 240.0f;

	/** 单栋建筑累计允许生效的最大切割次数，防止 PVP 长时间对局无限累积重放日志。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Budget", meta = (ClampMin = "1", ClampMax = "128"))
	int32 MaxOperationsPerBuilding = 32;

	/** 单栋建筑同时允许存活的活跃 Interactive 动态大块上限；超限时淘汰最早休眠的小块。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Budget", meta = (ClampMin = "1", ClampMax = "64"))
	int32 MaxActiveDynamicPiecesPerBuilding = 16;

	/** 大地图启用空间网络相关性裁剪，关闭全图常驻相关以降低服务端复制负载。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Network")
	bool bUseSpatialNetRelevancy = false;

	/** 启用空间网络相关性时的网络剔除距离（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Network", meta = (ForceUnits = cm, ClampMin = "2000.0", EditCondition = "bUseSpatialNetRelevancy"))
	float NetCullDistanceCm = 35000.0f;

	/** 根据当前 DataAsset 生成线程安全的纯值求解器配置。 */
	UE_API FMeshSliceSolverConfig BuildSolverConfig(int32 InCapMaterialID) const;
};

#undef UE_API
