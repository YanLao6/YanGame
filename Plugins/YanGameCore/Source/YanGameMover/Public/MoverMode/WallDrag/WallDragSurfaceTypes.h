#pragma once

#include "CoreMinimal.h"
#include "MoverTypes.h"

#include "WallDragSurfaceTypes.generated.h"

#define UE_API YANGAMEMOVER_API

/** 按碰撞面法线竖直分量划分的按面摩擦表面类型。 */
UENUM(BlueprintType)
enum class ESurfaceDragType : uint8
{
	/** 竖直墙面或倾斜墙面，执行侧压贴墙摩擦。 */
	Wall,

	/** 地面或可行走斜坡，执行贴地起伏摩擦或砸地直甩。 */
	Ground,

	/** 过陡倒悬或天花板，不执行倒挂摩擦并直接弹出。 */
	Ceiling
};

/** 3D 表面折线采样点：同时携带世界位置与局部表面外法线，用于构建正交表面标架。 */
USTRUCT(BlueprintType)
struct FWallDragSurfacePoint
{
	GENERATED_BODY()

	/** 路径中心在世界空间的坐标（已按目标胶囊支撑距沿表面外法线偏移）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag")
	FVector Location = FVector::ZeroVector;

	/** 该处表面单位外法线（世界空间，指向空气一侧）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag")
	FVector SurfaceNormal = FVector::UpVector;

	/** 紧凑量化序列化，供 LayeredMove 与网络回滚复现同一 3D 表面折线。 */
	UE_API void NetSerialize(FArchive& Ar);

	bool operator==(const FWallDragSurfacePoint& Other) const
	{
		return Location.Equals(Other.Location, 0.25) && SurfaceNormal.Equals(Other.SurfaceNormal, 0.02);
	}
};

/** 3D 表面折线采样参数（球体扫掠去噪、法线平滑、转角限制与窗洞桥接）。 */
USTRUCT(BlueprintType)
struct FWallDragSurfaceTraceParams
{
	GENERATED_BODY()

	/** 前探与回探球体扫掠半径（cm），用于过滤窗框、砖缝与碎裂边缘等高频凹凸。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "1", ForceUnits = "cm"))
	float SphereRadius = 26.0f;

	/** 沿推进方向与表面反向回探的探测距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "10", ForceUnits = "cm"))
	float ProbeDistance = 200.0f;

	/** 贴面目标胶囊半径（cm），用于解析支撑距与前向净空扫描。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "1", ForceUnits = "cm"))
	float CapsuleRadius = 34.0f;

	/** 贴面目标胶囊半高（cm），用于任意倾角下的精确零穿模支撑距。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "1", ForceUnits = "cm"))
	float CapsuleHalfHeight = 90.0f;

	/** 胶囊表面与实体墙面/地面之间的额外安全间隙（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0", ForceUnits = "cm"))
	float SurfaceClearance = 5.0f;

	/** 沿表面折线采样的单步弧长（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "10", ForceUnits = "cm"))
	float StepDistance = 60.0f;

	/** 摩擦减速度（cm/s²），用于按初速估算折线所需覆盖距离。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0"))
	float Deceleration = 600.0f;

	/** 保底沿面切向初速（cm/s），防止正面垂直撞墙时因切向速度投影接近零而过早截断折线。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MinEntrySpeed = 0.0f;

	/** 折线总长度硬上限（cm）；同时与理论停止距离取较小值。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "50", ForceUnits = "cm"))
	float MaxDistance = 2400.0f;

	/** 采样点数上限（内部再按网络包上限截断）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "2", ClampMax = "32"))
	int32 MaxPoints = 24;

	/** 表面外翻或平缓曲面处单步允许的最大法线偏转角（度）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "1", ClampMax = "89", ForceUnits = "degrees"))
	float MaxConvexStepDegrees = 35.0f;

	/** 内凹转角处允许的最大内折角（度），超出则判定遇阻并安全截断。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "1", ClampMax = "89", ForceUnits = "degrees"))
	float MaxConcaveCornerDegrees = 45.0f;

	/** 回探落空时允许沿切线桥接的最大断口/窗洞距离（cm），超出则判定表面到尽头。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0", ForceUnits = "cm"))
	float MaxGapBridgeDistance = 100.0f;

	/** 墙面模式下沿面拖拽允许的最大俯仰倾角（度），防止沿竖直墙无限垂直爬升。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0", ClampMax = "80", ForceUnits = "degrees"))
	float MaxWallPitchDegrees = 35.0f;

	/** 判定为 Ground（地面/斜坡）的最小法线 Z 分量阈值。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Classify", meta = (ClampMin = "0", ClampMax = "1"))
	float GroundMinNormalZ = 0.65f;

	/** 判定为 Ceiling（倒悬/天花板）的最大法线 Z 分量阈值。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Classify", meta = (ClampMin = "-1", ClampMax = "0"))
	float CeilingMaxNormalZ = -0.45f;

	/** 采样完成后对相邻法线执行的低通平滑迭代次数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0", ClampMax = "8"))
	int32 NormalSmoothIterations = 2;

	/** 低通平滑时左右邻点法线各自占用的权重。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace", meta = (ClampMin = "0", ClampMax = "0.45"))
	float NormalSmoothWeight = 0.25f;

	/** 墙面斜向下拖拽途中碰到地面时，是否标记地面转接以便业务层切换地面摩擦或甩飞。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace")
	bool bDetectGroundTransition = true;

	/** 表面查询是否同时包含 ECC_Destructible（可破坏建筑与 GeometryCollection）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|WallDrag|Trace")
	bool bIncludeDestructible = true;
};

/** 3D 表面折线采样结果。 */
USTRUCT(BlueprintType)
struct FWallDragSurfaceTraceResult
{
	GENERATED_BODY()

	/** 首个命中表面的分类结果。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	ESurfaceDragType SurfaceType = ESurfaceDragType::Ceiling;

	/** 采样并平滑后的 3D 表面折线点序列。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	TArray<FWallDragSurfacePoint> SurfacePath;

	/** 入射速度在首个表面切向上的投影初速（cm/s）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	float EntrySpeed = 0.0f;

	/** 首次碰撞点（世界空间）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector InitialImpactPoint = FVector::ZeroVector;

	/** 首次碰撞面法线（世界空间，单位向量）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector InitialSurfaceNormal = FVector::UpVector;

	/** 首次沿面切向（世界空间，单位向量）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector InitialTangent = FVector::ForwardVector;

	/** 是否因墙体尽头/悬崖边缘（超出窗洞桥接上限）而结束折线。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bEndedAtGap = false;

	/** 是否因前方障碍或内凹急转角而安全截断折线。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bEndedAtObstacle = false;

	/** 墙面斜向下拖行时是否因碰到地面而截断。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	bool bEndedAtGroundTransition = false;

	/** 墙面转接地面处的世界碰撞点。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector GroundTransitionPoint = FVector::ZeroVector;

	/** 墙面转接地面处的地面外法线。 */
	UPROPERTY(BlueprintReadOnly, Category = "Yan|WallDrag")
	FVector GroundTransitionNormal = FVector::UpVector;
};

/**
 * 3D 表面几何与竖直胶囊贴合的纯数学函数集合。
 * 全部函数不依赖 World/Actor，可安全运行于物理线程、回滚重演与单元测试。
 */
namespace WallDragSurface
{
	/** 根据法线竖直分量与配置阈值对表面分类；退化零法线归为 Ceiling。 */
	UE_API ESurfaceDragType ClassifySurfaceNormal(const FVector& SurfaceNormal, float GroundMinNormalZ = 0.65f, float CeilingMaxNormalZ = -0.45f);

	/**
	 * 计算竖直胶囊中心到任意倾角平面的精确零穿透支撑距离：
	 * d_support(N) = R + max(H - R, 0) * |Nz| + Clearance。
	 */
	UE_API float ComputeCapsuleSupportDistance(float CapsuleRadius, float CapsuleHalfHeight, const FVector& SurfaceNormal, float Clearance = 0.0f);

	/**
	 * 由沿面切线 Tangent 与表面外法线 SurfaceNormal 构造右手正交 3D 表面标架：
	 * OutTangent 沿前向切线，OutNormal 为正交化后的外法线，OutBitangent = OutNormal × OutTangent。
	 * 切线退化为零向量时返回 false。
	 */
	UE_API bool ComputeSurfaceFrame(const FVector& Tangent, const FVector& SurfaceNormal, FVector& OutTangent, FVector& OutNormal, FVector& OutBitangent);

	/** 将移动方向投影到表面切平面；正面垂直撞击时回退到 FallbackSlideDirection，并在墙面模式下钳制俯仰角。 */
	UE_API FVector ProjectDirectionOntoSurface(const FVector& MoveDirection, const FVector& SurfaceNormal, const FVector& FallbackSlideDirection, ESurfaceDragType SurfaceType, float MaxWallPitchDegrees);
}

#undef UE_API
