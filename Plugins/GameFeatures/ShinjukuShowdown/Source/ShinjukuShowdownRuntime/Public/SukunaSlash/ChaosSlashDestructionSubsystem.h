#pragma once

#include "Containers/Queue.h"
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "ChaosSlashDestructionSubsystem.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AChaosDestructibleActor;
class FChaosSlashSlideContactModifier;
class UChaosDestructionProfile;
class UGeometryCollectionComponent;
struct FChaosSlashSlidePairRegistry;

namespace Chaos
{
	class FPBDRigidsSolver;
}

/** 扇区射线直接命中 Chaos 几何体时的表面命中记录，用于确定入射点与未切穿时的表面斩痕贴合。 */
struct FChaosSlashDirectHit
{
	TWeakObjectPtr<UGeometryCollectionComponent> GeometryCollectionComp;
	int32 ItemIndex = INDEX_NONE;
	FVector ImpactPoint = FVector::ZeroVector;
	FVector ImpactNormal = FVector::UpVector;
};

/**
 * 纯 C++ Chaos 局部断连斩击调度子系统。
 *
 * 负责在权威端依据有界刀面仅对射线实际命中的 GeometryCollection 组件执行集群连接边最小割：
 * - 在物理线程遍历活跃集群（包含递归切出的内部集群），仅断开跨过切面且交点落入有界刀面窗口内的 ConnectivityEdges；
 * - 仅当残余连通图分裂出新连通岛时调用 Chaos 公开集群接口干净分裂为完整内部集群，保留内部全部连接以支持递归再切；
 * - 未切穿形成新连通岛时不炸碎任何碎块，永久保留已断开的连接并在入射面记入斩痕 Decal，补刀围合/切穿后整块脱落；
 * - 通过 AChaosDestructibleActor 的 FastArray 断连日志同步给客户端与晚加入玩家，保证各端集群拓扑一致。
 */
UCLASS(MinimalAPI)
class UChaosSlashDestructionSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~Begin USubsystem Interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~End USubsystem Interface

	/**
	 * 将有界斩击参数换算为定向薄盒世界变换（按 100 cm 单位盒换算 Scale）。
	 *
	 * @param WorldSlash 世界空间有界斩击参数
	 * @param BladeThicknessCm 刀缝厚度（cm，沿切面法线方向）
	 * @param OutBoxTransform 输出定向盒世界变换（含 Scale = Dimension / 100）
	 * @param OutBoxHalfExtents 输出定向盒的世界半尺寸（cm，用于有界切面求交与调试绘制）
	 * @return true 表示斩击几何合法并换算成功
	 */
	static UE_API bool ComputeOrientedSlashBoxTransform(
		const FWorldBoundedSlash& WorldSlash,
		float BladeThicknessCm,
		FTransform& OutBoxTransform,
		FVector& OutBoxHalfExtents);

	/**
	 * 纯几何判定一条集群连接边（两端点世界质心 WorldPosA、WorldPosB）是否跨过有界切平面且交点落入刀面窗口内。
	 *
	 * @param SlashInverseTransform 无缩放定向刀面世界变换的逆矩阵（局部 X=深度、Y=宽度、Z=切面法线距离）
	 * @param SlashHalfExtents 定向刀面局部半尺寸（cm）
	 * @param EdgePaddingCm 宽度与深度方向的边界容差（cm）
	 * @param WorldPosA 连接边端点 A 的世界位置
	 * @param WorldPosB 连接边端点 B 的世界位置
	 * @return true 表示该连接边横跨切口且应被断开
	 */
	static UE_API bool DoesConnectionCrossBoundedSlash(
		const FTransform& SlashInverseTransform,
		const FVector& SlashHalfExtents,
		double EdgePaddingCm,
		const FVector& WorldPosA,
		const FVector& WorldPosB);

	/**
	 * 在集群连接图上根据初始跨切面候选断边集过滤孤立单块边界凸粒：
	 * 若移除候选边后产生超过 2 个连通岛且存在仅由 1 块组成的孤立岛，
	 * 仅还原该孤立块与其单一最大相邻多碎块岛之间的候选边（绝不桥接两个主岛，且绝不将锚定块并入非锚定动态岛）。
	 *
	 * @param NumNodes 集群内子节点数量（局部索引范围 [0, NumNodes)）
	 * @param AllEdges 集群内当前全部无向连接边（局部索引对）
	 * @param AnchoredNodes 标记各节点是否处于锚定/运动学状态
	 * @param CandidateCutEdges 初始跨切面候选断边集合（经 FChaosConnectionCutRecord::PackEdgePair 打包）
	 * @param OutFinalCutEdges 输出过滤后的最终单面断边集合
	 */
	static UE_API void FilterIsolatedBoundarySlivers(
		int32 NumNodes,
		const TArray<TPair<int32, int32>>& AllEdges,
		const TBitArray<>& AnchoredNodes,
		const TSet<uint32>& CandidateCutEdges,
		TSet<uint32>& OutFinalCutEdges);

	/**
	 * 在客户端或自动化测试中，依据服务端同步的精确断边记录在物理线程确定性复现相同断连与内部集群分裂。
	 *
	 * @param GCComp 目标 GeometryCollection 组件
	 * @param CutRecord 服务端复制下发的断边记录
	 */
	static UE_API void ApplyReplicatedConnectionCutToComponent(
		UGeometryCollectionComponent* GCComp,
		const FChaosConnectionCutRecord& CutRecord);

	/**
	 * 在权威端执行一次完整的 Chaos 局部断连斩击下发。
	 *
	 * @param WorldSlash 世界空间有界斩击参数
	 * @param HitActors 扇区射线实际命中的可破坏 Actor 列表（用于唤醒网络休眠与摩天楼编组识别）
	 * @param DirectHits 射线直接命中的 Chaos 表面记录（用于未切穿时在入射面生成斩痕 Decal）
	 * @param ProfileOverride 可选的 Chaos 破坏配置覆写；留空时自动读取关卡内 ASlashScarManager 绑定的配置或默认 CDO
	 * @return true 表示成功下发 Chaos 断连指令
	 */
	UE_API bool ApplySlashField(
		const FWorldBoundedSlash& WorldSlash,
		const TArray<AActor*>& HitActors,
		const TArray<FChaosSlashDirectHit>& DirectHits,
		const UChaosDestructionProfile* ProfileOverride = nullptr);

	/** 立即在 GameThread 消费所有来自物理线程的断连结果（写入复制日志及未切穿表面斩痕），供异步回调与自动化测试同步调用。 */
	UE_API void FlushPendingCutResults();

	/** 返回本世界累计已下发的 Chaos 斩击次数（供自动化测试与诊断统计）。 */
	int32 GetDispatchedSlashFieldCount() const
	{
		return DispatchedSlashFieldCount;
	}

	/** 返回最近一次下发的定向盒中心与缩放变换（供调试与测试校验）。 */
	const FTransform& GetLastDispatchedBoxTransform() const
	{
		return LastDispatchedBoxTransform;
	}

private:
	struct FPendingCutGameThreadResult
	{
		TWeakObjectPtr<AChaosDestructibleActor> TargetActor;
		TArray<uint32> SeveredEdgePairs;
		FVector PlaneOrigin = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		FVector CutForward = FVector::ForwardVector;
		float ShearSlideSpeed = 0.0f;
		float SeparationSpeed = 0.0f;
		float TumbleSpeedRad = 0.0f;
		bool bDidSplitAnyCluster = false;
		bool bHasSurfaceScar = false;
		FVector ScarLocation = FVector::ZeroVector;
		FVector ScarNormal = FVector::UpVector;
		FVector ScarAxis = FVector::ForwardVector;
		float ScarLengthCm = 200.0f;
		float ScarWidthCm = 46.0f;
	};

	// 解析当前生效的 UChaosDestructionProfile
	const UChaosDestructionProfile* ResolveEffectiveProfile(const UChaosDestructionProfile* ProfileOverride) const;

	// 在物理求解器上按需注册切面滑离接触修改回调，并返回可供物理线程安全访问的共享注册表
	TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> EnsureSlideContactModifier(Chaos::FPBDRigidsSolver* Solver);

	// 当特殊技能具备断楼权限时，解锁同栋摩天楼位于切口高度及以上的锚定框
	void ReleaseSkyscraperUpperAnchorsIfAuthorized(
		const FWorldBoundedSlash& WorldSlash,
		const TArray<AActor*>& HitActors);

	// 在物理线程对射线实际命中的 GeometryCollection 代理执行有界连接边切断与整块集群分裂
	void DispatchConnectionCutToTargets(
		const FWorldBoundedSlash& WorldSlash,
		const FTransform& BoxTransform,
		const FVector& BoxHalfExtents,
		const UChaosDestructionProfile* Profile,
		const TArray<AActor*>& HitActors,
		const TArray<FChaosSlashDirectHit>& DirectHits);

	TSharedPtr<TQueue<FPendingCutGameThreadResult, EQueueMode::Mpsc>, ESPMode::ThreadSafe> PendingCutResults;
	TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> SlidePairRegistry;
	FChaosSlashSlideContactModifier* SlideContactModifier = nullptr;
	Chaos::FPBDRigidsSolver* RegisteredSlideSolver = nullptr;
	FTransform LastDispatchedBoxTransform = FTransform::Identity;
	int32 DispatchedSlashFieldCount = 0;
};

#undef UE_API
