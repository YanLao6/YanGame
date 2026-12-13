#pragma once

#include "Chaos/ChaosEngineInterface.h"
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"

#include "WallDragConfigDataAsset.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UContextualAnimSceneAsset;
class UGameplayEffect;

/** 抓持飞行命中地面或斜坡时的处理策略。 */
UENUM(BlueprintType)
enum class EGroundImpactBehavior : uint8
{
	/** 贴地 3D 摩擦拖行：复用 3D 表面标架折线与步进破坏/伤害，攻守采用地面侧后编队。 */
	GroundDrag,

	/** 直接甩飞：砸地冲击后不持续拖行，立即沿地面切线与向上外法线方向甩飞。 */
	DirectFling
};

/**
 * 按墙摩擦（WallDrag）玩法核心参数与资产引用配置。
 * 所有 GameplayEffect、CAS 动画场景、镜头震屏与 GameplayCue 均在此处由编辑器配置，C++ 零硬编码路径。
 */
UCLASS(MinimalAPI, BlueprintType)
class UWallDragConfigDataAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UE_API UWallDragConfigDataAsset();

	/** 撞击地面/斜坡时的默认行为策略。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Surface")
	EGroundImpactBehavior GroundImpactBehavior = EGroundImpactBehavior::GroundDrag;

	/** 3D 表面倾角分类与折线球体扫掠采样参数（含斜墙、不平整立面、窗洞桥接与凹角阈值）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Surface")
	FWallDragSurfaceTraceParams SurfaceTraceParams;

	/** 抓持飞行阶段（Carry）的速度、微重力、类下落空控与最大时长参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Carry")
	FWallDragCarryParams CarryParams;

	/** 飞行期间守方锚点相对攻方的前向偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Carry", meta = (ClampMin = "20", ForceUnits = "cm"))
	float CarryVictimForwardOffset = 76.0f;

	/** 飞行期间守方锚点相对攻方的竖直偏移（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Carry", meta = (ForceUnits = "cm"))
	float CarryVictimVerticalOffset = 0.0f;

	/** 服务端向守方刷新攻方飞行锚点快照的时间间隔（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Carry", meta = (ClampMin = "0.016", ClampMax = "0.2", ForceUnits = "s"))
	float CarryAnchorRefreshIntervalSeconds = 0.05f;

	/** 飞行期间前探撞面的扫掠前伸距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Carry", meta = (ClampMin = "30", ForceUnits = "cm"))
	float CarryProbeLookAheadDistance = 115.0f;

	/** 飞行前探撞面的球体扫掠半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Carry", meta = (ClampMin = "8", ForceUnits = "cm"))
	float CarryProbeSphereRadius = 28.0f;

	/** 撞面进入摩擦阶段时的保底沿面初速（cm/s），防止正面垂直撞墙导致速度归零。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float MinDragEntrySpeed = 950.0f;

	/** 按面摩擦沿线减速度（cm/s^2）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "0"))
	float DragDeceleration = 320.0f;

	/** 按面摩擦最大持续时长硬上限（秒），到期自动转入甩飞。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "0.2", ForceUnits = "s"))
	float MaxDragDurationSeconds = 2.4f;

	/** 触发步进伤害、负荷累积、定向断裂与摩擦 Cue 的沿面推进步长（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "20", ForceUnits = "cm"))
	float DistanceStepIntervalCm = 110.0f;

	/** 双人同步起滑前的起滑延迟窗口（毫秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "0", ForceUnits = "ms"))
	float GrindDelayMs = 60.0f;

	/** 撞面后双人切入贴面折线起点的缓动吸合时长（毫秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "0", ForceUnits = "ms"))
	float PullDurationMs = 70.0f;

	/** 吸合缓动时间重映射指数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "0.05"))
	float PullEaseExponent = 0.5f;

	/** 同步起滑悬停等待期间的收敛限速（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float MaxHoldSpeed = 900.0f;

	/** 墙面摩擦时攻方位于守方外法线外侧的附加间隙（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ClampMin = "0", ForceUnits = "cm"))
	float WallPairNormalGap = 6.0f;

	/** 地面摩擦时攻方相对守方的侧向偏移（cm，沿表面侧轴 B）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ForceUnits = "cm"))
	float GroundPairLateralOffset = 54.0f;

	/** 地面摩擦时攻方相对守方的切向偏移（cm，沿切线 T）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ForceUnits = "cm"))
	float GroundPairTrailingOffset = -42.0f;

	/** 是否优先从墙面摩擦 CAS 资产第 0 帧根变换推导攻守相对偏移。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag")
	bool bDeriveWallOffsetFromCAS = true;

	/** 摩擦期间攻方相对路径切线的水平偏角（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ForceUnits = "degrees"))
	float AttackerYawOffsetFromTangent = 0.0f;

	/** 摩擦期间守方相对路径切线的水平偏角（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag", meta = (ForceUnits = "degrees"))
	float VictimYawOffsetFromTangent = 0.0f;

	/** 贴面摩擦期间首选的 Mover 底层模式名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Drag")
	FName PreferredGrindMode = FName(TEXT("Falling"));

	/** 墙面/斜墙摩擦循环 CAS 资产（ExternalTrajectory 驱动）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> WallDragLoopSceneAsset;

	/** 墙面/常规甩飞终结 CAS 资产（RootMotion 驱动）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> WallFlingSceneAsset;

	/** 地面/斜坡摩擦循环 CAS 资产槽位（可选，留空时按降级开关处理）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> GroundDragSceneAsset;

	/** 地面甩飞终结 CAS 资产槽位（可选，留空时回退 WallFlingSceneAsset）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> GroundFlingSceneAsset;

	/** 当 GroundDragSceneAsset 尚未配置时，是否允许复用墙面摩擦动画进行贴地 3D 拖行；关闭则退化为 DirectFling。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Animation")
	bool bUseWallSceneFallbackForGround = true;

	/** 是否在步进节点对沿面 UGeometryCollectionComponent 施加局部定向断裂应力。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction")
	bool bEnableDestructionStrain = true;

	/** 探测沿面可破坏几何体的球体扫掠半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ClampMin = "10", ForceUnits = "cm"))
	float DestructionProbeRadius = 48.0f;

	/** 跨过表面沿法线正反双向扫掠的距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ClampMin = "10", ForceUnits = "cm"))
	float DestructionProbeDistance = 55.0f;

	/** 单次步进施加断裂应力的球形作用半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ClampMin = "10", ForceUnits = "cm"))
	float DestructionStrainRadius = 95.0f;

	/** 单次步进施加的外部断裂应力强度。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ClampMin = "0"))
	float DestructionExternalStrain = 500000.0f;

	/** 碎块顺沿摩擦切线飞散的初速分量（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float DestructionTangentVelocity = 650.0f;

	/** 碎块沿表面外法线弹出的初速分量（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float DestructionOutwardVelocity = 450.0f;

	/** 碎块向上的抛射初速分量（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Destruction", meta = (ForceUnits = "cm/s"))
	float DestructionUpwardVelocity = 220.0f;

	/** 播放 Fling CAS 时触发真实物理击飞与解绑的释放时刻（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "s"))
	float FlingReleaseDelaySeconds = 0.42f;

	/** 墙角空间受阻时沿表面外法线尝试外推寻找安全位姿的单步距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "5", ForceUnits = "cm"))
	float FlingWallClearanceNudgeStep = 35.0f;

	/** 墙角空间受阻时允许外推寻位的最大次数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0", ClampMax = "8"))
	int32 FlingWallClearanceMaxAttempts = 3;

	/** 经过墙面/地面摩擦后甩飞的物理击飞速度大小（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FlingWallLaunchSpeed = 1400.0f;

	/** 未撞面超时或天花板直甩的物理击飞速度大小（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FlingAirLaunchSpeed = 1100.0f;

	/** 墙面甩飞方向合成：末端水平切线权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0"))
	float FlingWallTangentWeight = 0.72f;

	/** 墙面甩飞方向合成：末端表面外法线权重（保证脱离墙面不穿墙）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0.1"))
	float FlingWallOutwardWeight = 0.65f;

	/** 墙面甩飞方向合成：世界向上权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling")
	float FlingWallUpwardWeight = 0.18f;

	/** 地面甩飞方向合成：末端切线权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0"))
	float FlingGroundTangentWeight = 0.90f;

	/** 地面甩飞方向合成：地面外法线权重（微抬离地不钻地）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0.1"))
	float FlingGroundOutwardWeight = 0.22f;

	/** 未撞面空飞直甩方向合成：飞行前向权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0"))
	float FlingAirForwardWeight = 0.95f;

	/** 未撞面空飞直甩方向合成：世界向上权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling")
	float FlingAirUpwardWeight = 0.18f;

	/** 甩飞释放时允许的最大向上速度上限（cm/s），防止墙面/地面/空甩把目标垂直抛飞冲天。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxFlingUpwardSpeed = 320.0f;

	/** 甩飞释放瞬间攻方保留的最大水平惯性速率（cm/s，竖直速度强制归零防止攻方升空）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float AttackerFlingFollowThroughSpeed = 240.0f;

	/** 甩飞释放后延迟恢复攻守双方胶囊碰撞的分离保护时长（秒），防止守方击飞瞬间撞击攻方胶囊导致双方弹飞。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0", ClampMax = "1.0", ForceUnits = "s"))
	float FlingPairContactClearDelaySeconds = 0.25f;

	/** 甩飞释放时施加禁止落地的持续时长（秒），防止立刻被地面摩擦吞掉击飞速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "s"))
	float NoLandingDurationSeconds = 0.20f;

	/** 按面摩擦每跨越一次步长施加给守方的步进效果（扣减生命并累积负荷 Load）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> DragTickEffect;

	/** 经历撞面摩擦后的强化甩飞终结伤害效果。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> FlingDamageWallEffect;

	/** 未撞面超时或天花板直甩时的基础终结伤害效果。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> FlingDamageAirEffect;

	/** 甩飞释放点的真实物理击飞效果（须为 UMoverLaunchGameplayEffect 或其蓝图子类，带 Load 倍率、Charge 消耗与 Break 窗口）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> FlingLaunchEffect;

	/** 抓取及摩擦初期施加给守方的短暂眩晕效果（结束后守方可使用挣脱）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> StunEffect;

	/** 抓取与摩擦期间挂在守方上的被抓互斥状态效果（应授予 Status.Grabbed）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> GrabbedEffect;

	/** 甩飞结束后施加给守方的短时防连抓保护效果（应授予 Status.ShinjukuShowdown.WallDrag.Immunity）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> ImmunityEffect;

	/** 会话期间挂在攻方上的活跃状态效果（可选，留空时由组件以临时标签维护 Status.ShinjukuShowdown.WallDrag.Active）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Effects")
	TSubclassOf<UGameplayEffect> AttackerActiveEffect;

	/** 被按方在抓持与摩擦期间是否默认强制切为第三人称以防眩晕。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Camera")
	bool bVictimForceThirdPerson = true;

	/** 攻方是否保持自身偏好视角（支持第一人称 FPP + 贴墙镜头修饰器）；关闭时攻方也将强制切为第三人称。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Camera")
	bool bAttackerKeepPreferredPerspective = true;

	/** 视角覆写栈优先级。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Camera")
	int32 CameraPerspectiveOverridePriority = 50;

	/** 撞击表面瞬间触发的 GameplayCue 标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag DragImpactCueTag;

	/** 未匹配特定物理材质时触发的默认摩擦步进 GameplayCue 标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag DefaultScrapeCueTag;

	/** 按物理材质类型区分的摩擦步进 GameplayCue 标签映射表。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	TMap<TEnumAsByte<EPhysicalSurface>, FGameplayTag> SurfaceScrapeCueTags;

	/** 甩飞释放瞬间触发的 GameplayCue 标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag FlingCueTag;

	/** 摩擦步进高频震屏目录标签（Camera.Shake.*）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (Categories = "Camera.Shake"))
	FGameplayTag DragStepCameraShakeTag;

	/** 摩擦步进震屏强度缩放。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (ClampMin = "0"))
	float DragStepCameraShakeScale = 0.55f;

	/** 甩飞释放重击震屏目录标签（Camera.Shake.*）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (Categories = "Camera.Shake"))
	FGameplayTag FlingCameraShakeTag;

	/** 甩飞释放震屏强度缩放。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WallDrag|Feedback", meta = (ClampMin = "0"))
	float FlingCameraShakeScale = 1.0f;

	/** 按表面类型解析应使用的摩擦循环 CAS 资产（含地面降级逻辑）。 */
	UE_API UContextualAnimSceneAsset* ResolveDragLoopSceneAsset(ESurfaceDragType SurfaceType) const;

	/** 按表面类型解析应使用的甩飞终结 CAS 资产（含地面回退逻辑）。 */
	UE_API UContextualAnimSceneAsset* ResolveFlingSceneAsset(ESurfaceDragType SurfaceType) const;

	/** 按命中的物理表面类型解析对应的摩擦步进 GameplayCue 标签。 */
	UE_API FGameplayTag ResolveScrapeCueTag(EPhysicalSurface SurfaceType) const;
};

#undef UE_API
