#pragma once

#include "CoreMinimal.h"
#include "Chaos/ChaosEngineInterface.h"
#include "Engine/DataAsset.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "ChaosDestructionProfile.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInterface;
class UNiagaraSystem;
class UStaticMesh;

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

	/** 断连分裂出的完整动态集群附加的倾倒翻滚角速度（rad/s）；低数值保留利刃平直切口错位滑落感。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|ConnectionCut", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float SplitBlockTumbleSpeedRad = 0.2f;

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

	/** 默认 GPU 二级碎屑与切口烟尘 Niagara 系统（走 GPU Distance Field 碰撞与世界 GPU PhysicsField 采样）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris")
	TObjectPtr<UNiagaraSystem> DefaultSecondaryDebrisSystem;

	/** 按物理表面类型区分的二级碎屑 Niagara 系统覆写表（混凝土、木质、玻璃等）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris")
	TMap<TEnumAsByte<EPhysicalSurface>, TObjectPtr<UNiagaraSystem>> SurfaceSecondaryDebrisOverrides;

	/** 单帧允许触发的最大二级碎屑爆发次数，防止连斩或大楼坍塌时挤占单帧提交预算。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ClampMin = "1", ClampMax = "64"))
	int32 MaxSecondaryDebrisBurstsPerFrame = 16;

	/** 每种二级碎屑 Niagara 系统允许并行的环形池组件上限，避免连斩或多目标斩击重置正在飞散的碎屑。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ClampMin = "1", ClampMax = "32"))
	int32 SecondaryDebrisPoolSizePerSystem = 8;

	/** 切缝每米跨度默认生成的二级实体碎块基数（伴随高速细屑子发射器放大总粒数）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ClampMin = "1.0", ClampMax = "200.0"))
	float SeamDebrisCountPerMeter = 28.0f;

	/** 单次切缝爆发的最小二级实体碎块数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ClampMin = "1", ClampMax = "256"))
	int32 MinSeamDebrisCount = 36;

	/** 单次切缝爆发的最大二级实体碎块数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ClampMin = "1", ClampMax = "512"))
	int32 MaxSeamDebrisCount = 110;

	/** 超过该距离的二级碎屑爆发将自动跳过以节省远景 GPU 开销（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ForceUnits = cm, ClampMin = "500.0"))
	float MaxSecondaryDebrisDistanceCm = 12000.0f;

	/** 向 UWorld::PhysicsField 注入瞬态 GPU 向量速度场时的速度倍率（驱动飞行中 GPU 二级碎屑受斩击风压影响）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float GPUPhysicsFieldImpulseMultiplier = 1.0f;

	/** 注入瞬态 GPU 物理场盒体在切面边界之外扩展的包络余量（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|SecondaryDebris", meta = (ForceUnits = cm, ClampMin = "0.0", ClampMax = "500.0"))
	float GPUPhysicsFieldBoundsPaddingCm = 80.0f;

	/** 是否为常驻 AChaosDestructibleActor 启用逐一级碎块隐藏静态网格距离场代理（服务 Lumen 间接光照与 GPU 距离场碰撞）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	bool bEnableDistanceFieldProxy = true;

	/** 默认用于逐碎块实例化距离场代理的 100cm 单位立方体静态网格（须开启 Mesh Distance Field）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	TObjectPtr<UStaticMesh> DefaultUnitBoxProxyMesh;

	/** 一级碎块脱离静止结构时的辅助距离场实例同步策略。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	EChaosDistanceFieldSyncMode DistanceFieldSyncMode = EChaosDistanceFieldSyncMode::HideOnDetach;

	/** 生成距离场代理实例时保留一级碎块所需的最小包围盒最大边长（cm），过滤过小碎粒减少距离场噪点。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField", meta = (ForceUnits = cm, ClampMin = "1.0", ClampMax = "200.0"))
	float MinChunkExtentCmForProxy = 20.0f;

	/** 脱离的自由残骸是否仅与静态场景表面（WorldStatic）碰撞，屏蔽与角色及其他碎块/可破坏物的硬碰撞阻塞（保留 Visibility 射线补刀）；未破坏宏观建筑与锚定底座始终保留完整碰撞。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|DebrisCollision")
	bool bDetachedDebrisStaticSurfaceOnly = true;

	/** 脱离的动态切割碎块集（含单块）的一级碎块数 <= 该阈值时立即进入短延时平滑消失流程；0 表示关闭按块数区分。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup", meta = (ClampMin = "0", ClampMax = "128"))
	int32 SmallClusterAutoRemoveMaxChunks = 10;

	/** 小碎块集脱离后保留在场景中的演出时长（秒），超过该时长后开始平滑缩小淡出。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "30.0"))
	float SmallClusterAutoRemoveDelaySeconds = 1.5f;

	/** 自由残骸平滑缩小淡出直至彻底禁用物理的过渡时长（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup", meta = (ForceUnits = s, ClampMin = "0.05", ClampMax = "10.0"))
	float SmallClusterFadeOutDurationSeconds = 0.8f;

	/** 是否在大块自由残骸落到静态场景表面进入稳态后自动快速平滑缩小消失并禁用物理。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup")
	bool bAutoRemoveSettledLargeDebris = true;

	/** 大块自由残骸落到静态场景表面进入低速/休眠稳态后保留的演出时长（秒），超过后立刻平滑消失。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "30.0"))
	float DetachedDebrisSettledRemoveDelaySeconds = 1.8f;

	/** 自由残骸的最长存活兜底时长（秒），即使在斜坡持续滚动也会在到期后平滑消失。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup", meta = (ForceUnits = s, ClampMin = "0.5", ClampMax = "60.0"))
	float DetachedDebrisMaxLifetimeSeconds = 6.0f;

	/** 判定自由残骸已在静态场景表面停稳的最大线速度阈值（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Cleanup", meta = (ForceUnits = "cm/s", ClampMin = "1.0", ClampMax = "300.0"))
	float DetachedDebrisSettledSpeedThresholdCm = 45.0f;

	/** 动态切割集群的初始/深穿透解穿最大推开速度上限（cm/s），防止 Voronoi 凸齿深嵌瞬间弹飞。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ForceUnits = "cm/s", ClampMin = "10.0", ClampMax = "1000.0"))
	float MaxClusterDepenetrationVelocity = 90.0f;

	/** 动态切割集群允许的最大线速度上限（cm/s），覆盖正常坠落与滑移并封顶异常碰撞飞天。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ForceUnits = "cm/s", ClampMin = "100.0", ClampMax = "5000.0"))
	float MaxDynamicClusterLinearSpeed = 1050.0f;

	/** 动态切割集群允许的最大角速度上限（rad/s），防止互撞后高速狂转飞出。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ForceUnits = "rad/s", ClampMin = "0.5", ClampMax = "30.0"))
	float MaxDynamicClusterAngularSpeedRad = 4.5f;

	/** 动态切割集群的线性空气阻尼，赋予大碎块沉重稳健的坠落质感。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ClampMin = "0.0", ClampMax = "5.0"))
	float DynamicClusterLinearDrag = 0.25f;

	/** 动态切割集群的角空气阻尼，加速收敛互撞后的倾倒旋转。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float DynamicClusterAngularDrag = 0.65f;

	/** 动态切割集群的入睡速度阈值倍率（>1 加速落地稳态大块入睡，大幅减轻多刀后的 CPU 碰撞求解开销）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ClampMin = "0.5", ClampMax = "10.0"))
	float DynamicClusterSleepThresholdMultiplier = 2.5f;

	/** 任意两块动态切割大块互撞时，单物理步允许的最大穿透纠偏位移（cm），彻底消除凸齿挤压弹射飞天。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|PhysicsGuard", meta = (ForceUnits = cm, ClampMin = "0.2", ClampMax = "20.0"))
	float MaxClusterPairDepenetrationStepCm = 1.2f;

	/** 主动开启碎块时间暂停/慢动作时的目标时间倍率（0 为彻底定格，0.02~0.08 为极度慢动作悬空）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float DebrisTimeSlowScale = 0.03f;

	/** 主动开启碎块时间暂停/慢动作的最大持续时长（秒）；到期自动恢复正常下落，期间再次按键可提前解除。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation", meta = (ForceUnits = s, ClampMin = "0.5", ClampMax = "60.0"))
	float DebrisTimeSlowDurationSeconds = 10.0f;

	/** 慢动作期间新切开的碎块先以正常速度滑出切缝的缓冲时长（秒），让切口张力先显现再悬停。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "2.0"))
	float DebrisTimeSlowPostCutDelaySeconds = 0.10f;

	/** 碎块由正常流速过渡到目标慢动作倍率的缓入时长（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "2.0"))
	float DebrisTimeSlowEaseInSeconds = 0.15f;

	/** 慢动作结束或提前解除时恢复到 1.0x 正常流速的缓出时长（秒）；0 表示瞬间恢复满重力砸落。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation", meta = (ForceUnits = s, ClampMin = "0.0", ClampMax = "2.0"))
	float DebrisTimeSlowEaseOutSeconds = 0.0f;

	/** 碎块时间暂停作用半径（cm）；0 表示全图所有动态破坏碎块均进入慢动作。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|TimeDilation", meta = (ForceUnits = cm, ClampMin = "0.0"))
	float DebrisTimeSlowRadiusCm = 0.0f;

	/** 根据蓄力进度 [0, 1] 插值计算本次斩击的外部断裂应力。 */
	UE_API float EvaluateExternalStrain(float ChargeAlpha) const;

	/** 根据物理表面类型解析对应的二级碎屑 Niagara 系统，无覆写时回退默认系统。 */
	UE_API UNiagaraSystem* ResolveSecondaryDebrisSystem(EPhysicalSurface SurfaceType) const;
};

#undef UE_API
