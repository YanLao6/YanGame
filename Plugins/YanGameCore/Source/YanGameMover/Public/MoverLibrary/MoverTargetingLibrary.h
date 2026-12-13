#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"

#include "MoverTargetingLibrary.generated.h"

#define UE_API YANGAMEMOVER_API

class AActor;
class APawn;
class UMoverComponent;
class UGameplayEffect;
class UWorld;
struct FHitResult;

/** 游戏线程中的 Mover 目标与路径扫描；结果不能在物理线程或回滚中重新查询。 */
UCLASS(MinimalAPI)
class UMoverTargetingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * 从摄像机位置沿前向量做钩锁 LineTrace（WorldStatic 通道），返回是否命中及命中点。
	 * 自动忽略 Pawn 自身。MaxDistance 为本次探测最大距离（cm）。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|Grappling")
	static UE_API bool LineTraceForGrapple(UMoverComponent* MoverComp, float MaxDistance, FVector& OutImpactPoint);

	/**
	 * 沿给定方向扫描瞬移终点，以角色自身胶囊为形状做 sweep，被挡则停在障碍前。
	 *
	 * 终点必须由发起端一次算定并随输入上传：扫描依赖 game-thread 的碰撞场景，
	 * 客户端与服务器各自扫描不保证得到同一结果，两端各算一次会造成轨迹分歧。
	 * 不校验落点是否可站立——瞬移到空中由后续的下落模式接管，属预期行为。
	 *
	 * @param Direction         瞬移方向（世界空间，内部归一化）
	 * @param MaxDistance       最大瞬移距离（cm）
	 * @param OutTargetLocation 扫描所得终点（世界空间，胶囊中心）
	 * @return 方向或距离无效时返回 false，Out 参数不写入
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|Blink")
	static UE_API bool SweepBlinkTarget(UMoverComponent* MoverComp, FVector Direction, float MaxDistance, FVector& OutTargetLocation);

	/**
	 * 扫描贴身抓取目标：取当前速度方向前方扇形内、最近的一个带 ASC 的 Pawn。
	 *
	 * 方向基准取速度而非视线——抓取由冲刺撞上触发，判定的是「撞到」而非「瞄准」，
	 * 擦身而过不应命中。判定在发起端做一次即定，落位点随输入包上传，服务器不重算：
	 * 目标位置在发起端是插值外推的结果，两端各自扫描不保证得到同一落点。
	 *
	 * 落位点与目标等高，且水平取双方胶囊半径之和加间隙——抓取双方的垂直运动靠同一
	 * 运动方程保持同步，一方先落地即破坏守恒，故不允许有高度差；留出间隙则是为了
	 * 两个物理体从不产生穿透，否则接触约束会把贴住的双方持续推开。
	 *
	 * @param SearchRadius      搜索半径（cm）
	 * @param HalfAngleDegrees  与速度方向的夹角在此以内才算命中
	 * @param SurfaceClearance  两胶囊表面之间额外留出的间隙（cm）
	 * @param OutAnchorPoint    发起方应当停靠的落位点（世界空间）
	 * @return 未找到目标时返回 nullptr，Out 参数不写入
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|Clinch")
	static UE_API APawn* FindClinchTarget(UMoverComponent* MoverComp, float SearchRadius, float HalfAngleDegrees, float SurfaceClearance, FVector& OutAnchorPoint);

	/**
	 * 预扫描贴墙推进的路径折线：自被推方位置探到墙面，再沿墙面逐步采样出一条贴合曲面的折线。
	 *
	 * 权威裁决与客户端预测分别调用；各自在游戏线程一次取定折线，不随墙体移动而更新。
	 * 折线取的是发起方的行进位置（已含离墙间隙与双方身位）。
	 *
	 * 采样在下列任一情形提前收尾，此时折线短于理论推进距离，推进随之提前结束：
	 * 前方被阻挡（内凹角、柱子）、侧向探不到墙（墙到头）、法线退化（非竖直面）。
	 *
	 * @param TargetLocation    被推方位置，探墙自此出发
	 * @param WallProbeDistance 探墙距离（cm），超出即认为附近无墙
	 * @param PairSeparation    折线与墙面的距离（cm），须容得下被推方加间隙
	 * @param StepDistance      沿墙采样步长（cm），越小越贴合曲面，代价是点数上限更快耗尽
	 * @param Deceleration      摩擦减速度（cm/s²），与初速共同决定折线需要多长
	 * @param MaxPoints         折线点数上限，内部再按输入包的上限收紧
	 * @param OutPath           采样所得折线（世界空间）
	 * @param OutEntrySpeed     速度在墙面内的投影长度（cm/s）
	 * @return 未找到墙面或折线不足两点时返回 false，Out 参数不保证有效
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|WallGrind")
	static UE_API bool TraceWallGrindPath(UMoverComponent* MoverComp,
	                                      FVector          TargetLocation,
	                                      float            WallProbeDistance,
	                                      float            PairSeparation,
	                                      float            StepDistance,
	                                      float            Deceleration,
	                                      int32            MaxPoints,
	                                      TArray<FVector>& OutPath,
	                                      float&           OutEntrySpeed);

	/** 向权威双人裁决器提供轨迹与首段的墙面外法线。 */
	static UE_API bool TraceWallGrindPathWithNormal(UMoverComponent* MoverComp, FVector TargetLocation, float WallProbeDistance,
		float WallClearance, float StepDistance, float Deceleration, int32 MaxPoints, TArray<FVector>& OutPath,
		float& OutEntrySpeed, FVector& OutWallNormal);

	/**
	 * 3D 表面标架折线采样：从 Origin 沿 MoveVelocity 执行球体扫掠探面（含 WorldStatic + 可选 Destructible），
	 * 自动分类表面倾角（Wall / Ground / Ceiling），并在斜墙、不平整外立面、曲面、窗洞缺口与内凹障碍处稳健生成折线。
	 */
	static UE_API bool TraceWallDragSurfacePath(
		const UWorld* World,
		const FVector& Origin,
		const FVector& MoveVelocity,
		const FVector& FallbackSlideDirection,
		const FWallDragSurfaceTraceParams& Params,
		TConstArrayView<const AActor*> IgnoredActors,
		FWallDragSurfaceTraceResult& OutResult);

	/** 基于已命中的首次碰撞结果采样 3D 表面标架折线，供飞行撞面后无缝转入贴面摩擦复用。 */
	static UE_API bool TraceWallDragSurfacePathFromHit(
		const UWorld* World,
		const FHitResult& InitialHit,
		const FVector& MoveVelocity,
		const FVector& FallbackSlideDirection,
		const FWallDragSurfaceTraceParams& Params,
		TConstArrayView<const AActor*> IgnoredActors,
		FWallDragSurfaceTraceResult& OutResult);

	/** 在服务端已开启的 GAS 窗口内持续等待有效撞击。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Yan|Mover|WallGrind")
	static UE_API bool OpenWallGrindWindow(UMoverComponent* MoverComp, float SearchRadius, float HalfAngleDegrees, float MinImpactSpeed,
		float WallProbeDistance, float PairSeparation, float StepDistance, float Deceleration, int32 MaxPoints, float GrindDelayMs,
		TSubclassOf<UGameplayEffect> StunEffect, TSubclassOf<UGameplayEffect> GrabbedEffect);

	/** 关闭等待命中窗口，并解除当前已调度或活跃的双方移动。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Yan|Mover|WallGrind")
	static UE_API void CloseWallGrindWindow(UMoverComponent* MoverComp);

	/**
	 * 校验自视点 ViewLocation 到目标点 TargetPoint 是否具备无世界遮挡的视线（ECC_Visibility 通道）。
	 *
	 * 自动忽略发起方 OriginActor 与目标 TargetActor 自身；若目标为 Pawn 且主探测点被半身掩体挡住，
	 * 会补测一次目标视点高度（GetPawnViewLocation），兼顾探头目标可选中与整墙穿透必拦截。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Mover|Targeting")
	static UE_API bool HasLineOfSightToTarget(const AActor* OriginActor, FVector ViewLocation, const AActor* TargetActor, FVector TargetPoint);
};

#undef UE_API
