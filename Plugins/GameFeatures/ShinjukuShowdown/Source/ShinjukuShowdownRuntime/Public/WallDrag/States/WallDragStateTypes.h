#pragma once

#include "CoreMinimal.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"

#include "WallDragStateTypes.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UContextualAnimSceneAsset;
class UMoverComponent;

/** 抓持飞行命中地面或斜坡时的处理策略。 */
UENUM(BlueprintType)
enum class EGroundImpactBehavior : uint8
{
	/** 贴地 3D 摩擦拖行：复用 3D 表面标架折线与步进破坏/伤害，攻守采用地面侧后编队。 */
	GroundDrag,

	/** 直接甩飞：砸地冲击后不持续拖行，立即沿地面切线与向上外法线方向甩飞。 */
	DirectFling
};

/** 抓持飞行命中表面后的策略裁决结果。 */
UENUM(BlueprintType)
enum class EWallDragCarryImpactDecision : uint8
{
	EnterWallDrag,
	EnterGroundDrag,
	EnterDirectFling
};

/** 贴墙摩擦期间墙体相对攻方前进方向的左右侧方位。 */
UENUM(BlueprintType)
enum class EWallDragWallSide : uint8
{
	/** 墙体位于攻方左侧（墙面外法线指向前进方向右侧）。 */
	LeftWall,

	/** 墙体位于攻方右侧（墙面外法线指向前进方向左侧）。 */
	RightWall
};

/** 切入贴墙/贴地摩擦状态时携带的强类型切换载荷。 */
USTRUCT(BlueprintType)
struct FWallDragSurfaceTransitionData
{
	GENERATED_BODY()

	/** 预采样的 3D 表面折线结果。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FWallDragSurfaceTraceResult TraceResult;

	/** 初始撞面世界坐标。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector ImpactPoint = FVector::ZeroVector;

	/** 初始撞面外法线。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector ImpactNormal = FVector::UpVector;

	/** 墙体所在侧方位（用于驱动左右镜像 CAS 与特写镜头侧向防穿墙）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	EWallDragWallSide WallSide = EWallDragWallSide::LeftWall;

	/** 待与贴面起滑同帧结束的抓持飞行会话编号。 */
	UPROPERTY()
	uint64 CarrySessionId = 0;

	/** 跨阶段保持的配对胶囊接触禁用会话编号。 */
	UPROPERTY()
	uint64 PairContactSessionId = 0;

	/** 抓持飞行控制效果递增序号。 */
	UPROPERTY()
	uint32 CarryUpdateSequence = 0;

	/** 本次会话是否已经执行过斜墙碰地转贴地。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bHasTransitionedWallToGround = false;
};

/** 切入终结甩飞状态时携带的强类型切换载荷。 */
USTRUCT(BlueprintType)
struct FWallDragFlingTransitionData
{
	GENERATED_BODY()

	/** 是否来自贴墙/贴地表面摩擦（false 表示空飞松键或超时直甩）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bFromSurfaceDrag = false;

	/** 结束时的表面分类。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	ESurfaceDragType SurfaceType = ESurfaceDragType::Wall;

	/** 透传自贴墙摩擦阶段的左右墙方位，保证终结 CAS、脱手收势与特写机位朝向一致。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	EWallDragWallSide WallSide = EWallDragWallSide::LeftWall;

	/** 末端推进切线或空飞前向。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector ForwardOrTangent = FVector::ForwardVector;

	/** 末端表面外法线。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector SurfaceNormal = FVector::UpVector;

	/** 末端表面或受击方位置。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector EndLocation = FVector::ZeroVector;

	/** 若从抓持飞行直转甩飞且尚未终止 Carry，由甩飞阶段补发终止效果。 */
	UPROPERTY()
	uint64 CarrySessionId = 0;

	/** 跨阶段保持的配对胶囊接触禁用会话编号。 */
	UPROPERTY()
	uint64 PairContactSessionId = 0;

	/** 抓持飞行控制效果递增序号。 */
	UPROPERTY()
	uint32 CarryUpdateSequence = 0;
};

/** 甩飞安全速度与方向合成的纯数值参数配置。 */
USTRUCT(BlueprintType)
struct FWallDragFlingMathConfig
{
	GENERATED_BODY()

	/** 经过墙面/地面摩擦后甩飞的物理击飞速度大小（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FlingWallLaunchSpeed = 1400.0f;

	/** 未撞面超时或天花板直甩的物理击飞速度大小（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float FlingAirLaunchSpeed = 1100.0f;

	/** 墙面甩飞方向合成：末端水平切线权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0"))
	float FlingWallTangentWeight = 0.72f;

	/** 墙面甩飞方向合成：末端表面外法线权重（保证脱离墙面不穿墙）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0.1"))
	float FlingWallOutwardWeight = 0.65f;

	/** 墙面甩飞方向合成：世界向上权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling")
	float FlingWallUpwardWeight = 0.18f;

	/** 地面甩飞方向合成：末端切线权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0"))
	float FlingGroundTangentWeight = 0.90f;

	/** 地面甩飞方向合成：地面外法线权重（微抬离地不钻地）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0.1"))
	float FlingGroundOutwardWeight = 0.22f;

	/** 未撞面空飞直甩方向合成：飞行前向权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0"))
	float FlingAirForwardWeight = 0.95f;

	/** 未撞面空飞直甩方向合成：世界向上权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling")
	float FlingAirUpwardWeight = 0.18f;

	/** 甩飞释放时允许的最大向上速度上限（cm/s），防止墙面/地面/空甩把目标垂直抛飞冲天。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Fling", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxFlingUpwardSpeed = 320.0f;
};

/** 沿面摩擦步进触发 Chaos GeometryCollection 局部定向断裂的配置。 */
USTRUCT(BlueprintType)
struct FWallDragDestructionConfig
{
	GENERATED_BODY()

	/** 是否在步进节点对沿面 UGeometryCollectionComponent 施加局部定向断裂应力。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction")
	bool bEnableDestructionStrain = true;

	/** 探测沿面可破坏几何体的球体扫掠半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ClampMin = "10", ForceUnits = "cm"))
	float DestructionProbeRadius = 48.0f;

	/** 跨过表面沿法线正反双向扫掠的距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ClampMin = "10", ForceUnits = "cm"))
	float DestructionProbeDistance = 55.0f;

	/** 单次步进施加断裂应力的球形作用半径（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ClampMin = "10", ForceUnits = "cm"))
	float DestructionStrainRadius = 120.0f;

	/** 单次步进施加的外部断裂应力强度。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ClampMin = "0"))
	float DestructionExternalStrain = 750000.0f;

	/** 碎块顺沿摩擦切线飞散的初速分量（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float DestructionTangentVelocity = 650.0f;

	/** 碎块沿表面外法线弹出的初速分量（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float DestructionOutwardVelocity = 450.0f;

	/** 碎块向上的抛射初速分量（cm/s）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction", meta = (ForceUnits = "cm/s"))
	float DestructionUpwardVelocity = 220.0f;
};

/** 按墙摩擦纯数学与策略裁决工具集（无 World/Actor 依赖，便于单元测试与多状态复用）。 */
namespace WallDragMath
{
	/**
	 * 在 UE 左手坐标系下按 s = N · (U × T) 判定墙体位于攻方左侧还是右侧：
	 * s >= 0 返回 LeftWall，s < 0 返回 RightWall。
	 */
	UE_API EWallDragWallSide ComputeWallSide(const FVector& Tangent, const FVector& SurfaceNormal);

	/** 返回与左右墙方位对应的特写镜头侧向符号（LeftWall -> -1.0，RightWall -> +1.0）。 */
	UE_API float GetCameraWallSideSign(EWallDragWallSide WallSide);

	/** 根据左右墙方位解析对应的镜像 CAS 资产，任一侧留空时自动回退另一侧。 */
	UE_API UContextualAnimSceneAsset* ResolveMirroredSceneAsset(EWallDragWallSide WallSide, UContextualAnimSceneAsset* LeftWallAsset, UContextualAnimSceneAsset* RightWallAsset);

	/** 根据命中表面分类与配置裁决下一步流转：墙面摩擦、地面摩擦或直接甩飞。 */
	UE_API EWallDragCarryImpactDecision EvaluateCarryImpactDecision(ESurfaceDragType SurfaceType, EGroundImpactBehavior GroundBehavior, bool bHasValidSurfacePath, bool bHasGroundSceneOrFallback);

	/** 由 CAS 第 0 帧相对位姿与表面分类推导 3D 表面标架 (T, N_perp, B) 下的攻守偏移与切线偏角。 */
	UE_API void ComputeSurfaceFrameFormationOffsets(ESurfaceDragType SurfaceType,
	                                                const FTransform& AttackerRootInScene,
	                                                const FTransform& VictimRootInScene,
	                                                float AttackerCapsuleRadius,
	                                                float VictimCapsuleRadius,
	                                                float WallNormalGap,
	                                                float GroundLateralOffset,
	                                                float GroundTrailingOffset,
	                                                bool bDeriveWallOffsetFromCAS,
	                                                float ConfigAttackerYawOffset,
	                                                float ConfigVictimYawOffset,
	                                                FVector& OutAttackerOffset,
	                                                FVector& OutVictimOffset,
	                                                float& OutAttackerYawOffset,
	                                                float& OutVictimYawOffset);

	/** 合成安全的世界空间甩飞速度向量，确保撞面结束时严格向表面外侧前方抛出并受最大上升速度钳制。 */
	UE_API FVector ComputeSafeFlingVelocity(bool bFromSurfaceDrag,
	                                        ESurfaceDragType SurfaceType,
	                                        const FVector& ForwardOrTangent,
	                                        const FVector& SurfaceNormal,
	                                        const FWallDragFlingMathConfig& Config);
}

/** 按墙摩擦跨状态共用的 Mover、胶囊与 CAS 协作工具（消除 Carry / SurfaceDrag / Fling 间重复实现）。 */
namespace WallDragMoverUtils
{
	/** 分配全局唯一非零会话编号，供 Carry 与配对胶囊接触同步使用。 */
	UE_API uint64 AllocateWallDragMoverSessionId();

	/** 读取 Pawn 根胶囊尺寸，缺失胶囊时返回标准默认尺寸。 */
	UE_API void GetPawnCapsuleDimensions(const APawn& Pawn, float& OutRadius, float& OutHalfHeight);

	/** 向攻守双端下发终止抓持飞行的控制效果。 */
	UE_API void SendCarryEndEffects(UMoverComponent* AttackerMover, UMoverComponent* VictimMover, uint64 CarrySessionId, uint32& InOutSequence, bool bClearPairContact, int32 TargetServerFrame = INDEX_NONE);

	/** 向攻守双端下发恢复配对胶囊碰撞的即时效果（支持可选延迟分离窗口）。 */
	UE_API void ClearPairContacts(UMoverComponent* AttackerMover, UMoverComponent* VictimMover, uint64 PairContactSessionId, int32 TargetServerFrame = INDEX_NONE, float ExtraDelaySeconds = 0.0f);

	/** 兜底强制攻守双方离开当前活跃 CAS 场景。 */
	UE_API void ForceStopParticipantsCAS(AActor* Attacker, AActor* Victim);

	/** 提取双人 CAS 资产第 0 帧相对场景根变换。 */
	UE_API bool TryExtractSceneFrameZeroRoots(UContextualAnimSceneAsset* SceneAsset, APawn& Attacker, APawn& Victim, FTransform& OutAttackerInScene, FTransform& OutVictimInScene);
}

#undef UE_API
