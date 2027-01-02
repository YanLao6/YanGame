#pragma once

#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "ChaosSlashDestructionSubsystem.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AChaosDestructibleActor;
class FChaosDebrisTimeDilationCallback;
class FChaosSlashSlideContactModifier;
class UChaosDestructionProfile;
class UGeometryCollectionComponent;
class UNiagaraComponent;
class UNiagaraSystem;
struct FChaosDebrisTimeDilationRegistry;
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
	 * 依据实际切断连接边与切面的世界交点集合，在切面正交基（CutForward, Lateral, PlaneNormal）下收束出实体真实切缝中心与半宽/半深，
	 * 避免二级碎屑按整把刀的理论最大窗口稀疏撒入空气。
	 */
	static UE_API bool ComputeSeveredSeamBounds(
		const FVector& PlaneOrigin,
		const FVector& PlaneNormal,
		const FVector& CutForward,
		TConstArrayView<FVector> SeamCrossPoints,
		float MaxHalfWidthCm,
		float MaxHalfDepthCm,
		FVector& OutSeamCenter,
		float& OutHalfWidthCm,
		float& OutHalfDepthCm);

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

	/** 立即在 GameThread 消费所有来自物理线程的断连结果（写入复制日志、二级碎屑、距离场同步、小碎块自动清理注册及未切穿表面斩痕）。 */
	UE_API void FlushPendingCutResults();

	/** 推进待自动清理小碎块集的延迟倒计时、原生 Decay 平滑缩小与最终物理禁用（由按需 Ticker 自动驱动，也供自动化测试确定性推进）。 */
	UE_API void TickSmallClusterRemovals(float DeltaTime);

	/**
	 * 提交一次 GPU 二级碎屑爆发请求：按距离与同帧预算节流后，通过池化 UNiagaraComponent 触发 GPU 粒子爆发。
	 *
	 * @param Burst 切口或碎块断裂触发的碎屑爆发参数
	 * @param ProfileOverride 可选配置覆写
	 * @return true 表示通过节流与距离检查并完成派发（包含已配置的 Niagara 系统或有效计数记录）
	 */
	UE_API bool SubmitSecondaryDebrisBurst(
		const FChaosSecondaryDebrisBurst& Burst,
		const UChaosDestructionProfile* ProfileOverride = nullptr);

	/**
	 * 向世界 GPU PhysicsField（UWorld::PhysicsField）提交一次有界瞬态向量速度场命令，
	 * 供所有采样 UNiagaraDataInterfacePhysicsField 的 GPU 二级碎屑实时响应斩击风压与技能冲击力场。
	 *
	 * @param BoxTransform 定向盒世界变换（按 100cm 单位盒换算 Scale）
	 * @param LinearVelocityWorld 盒内施加的世界空间目标线速度向量（cm/s）
	 * @return true 表示成功写入世界 GPU PhysicsField 命令缓冲
	 */
	UE_API bool SubmitTransientGPUPhysicsField(
		const FTransform& BoxTransform,
		const FVector& LinearVelocityWorld);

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

	/** 返回本世界累计成功派发的二级碎屑爆发次数（供诊断与测试校验）。 */
	int32 GetDispatchedSecondaryDebrisBurstCount() const
	{
		return DispatchedSecondaryDebrisBurstCount;
	}

	/** 返回本世界累计成功提交的世界 GPU PhysicsField 命令次数（供诊断与测试校验）。 */
	int32 GetDispatchedGPUPhysicsFieldCount() const
	{
		return DispatchedGPUPhysicsFieldCount;
	}

	/** 返回当前池化的常驻二级碎屑 Niagara 组件实例总数。 */
	UE_API int32 GetPooledSecondaryDebrisComponentCount() const;

	/** 返回最近一次成功触发二级碎屑使用的 Niagara 组件实例（供测试验证环形池轮转复用）。 */
	UNiagaraComponent* GetLastDispatchedDebrisComponent() const
	{
		return LastDispatchedDebrisComponent.Get();
	}

	/** 返回最近一次成功派发的二级碎屑爆发载荷（供测试断言校验）。 */
	const FChaosSecondaryDebrisBurst& GetLastDispatchedSecondaryDebrisBurst() const
	{
		return LastDispatchedSecondaryDebrisBurst;
	}

	/** 返回当前等待自动平滑消失的小碎块集队列数量（供诊断与测试校验）。 */
	UE_API int32 GetPendingSmallClusterRemovalCount() const;

	/** 返回当前等待自动平滑消失的全部自由残骸（含落地大块与小碎块）队列数量（供诊断与测试校验）。 */
	UE_API int32 GetPendingDetachedDebrisRemovalCount() const;

	/** 返回累计已自动平滑消失并禁用物理的自由残骸集群总数（供诊断与测试校验）。 */
	int32 GetAutoRemovedSmallClusterCount() const
	{
		return AutoRemovedSmallClusterCount;
	}

	/** 计算脱离自由残骸专用的“仅静态场景表面 + 保留射线查询”碰撞阻挡通道掩码（供双端过滤与测试校验）。 */
	static UE_API uint64 GetDetachedDebrisStaticOnlyBlockChannelMask();

	/** 解析当前世界生效的 UChaosDestructionProfile。 */
	UE_API const UChaosDestructionProfile* ResolveEffectiveProfile(const UChaosDestructionProfile* ProfileOverride = nullptr) const;

	/**
	 * 权威端开启碎块局部时间暂停/慢动作场，并经 ASlashScarManager 同步至全图客户端。
	 *
	 * @param Origin 施法者世界位置（仅在配置了局部球形半径 > 0 时作为作用中心）
	 * @param ProfileOverride 可选破坏配置覆写
	 * @return true 表示成功开启慢动作场
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|TimeDilation")
	UE_API bool ActivateDebrisTimeDilation(
		const FVector& Origin = FVector::ZeroVector,
		const UChaosDestructionProfile* ProfileOverride = nullptr);

	/**
	 * 权威端提前解除碎块时间暂停/慢动作场，使全图悬空碎块立即恢复速度与重力下落。
	 *
	 * @param ProfileOverride 可选破坏配置覆写
	 * @return true 表示成功发出解除指令
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|TimeDilation")
	UE_API bool DeactivateDebrisTimeDilation(const UChaosDestructionProfile* ProfileOverride = nullptr);

	/**
	 * 权威端切换碎块时间暂停/慢动作开关（未激活时开启，已激活时提前解除下落）。
	 *
	 * @param Origin 施法者世界位置
	 * @param ProfileOverride 可选破坏配置覆写
	 * @return true 表示切换后处于开启状态，false 表示切换后已恢复正常速度
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|TimeDilation")
	UE_API bool ToggleDebrisTimeDilation(
		const FVector& Origin = FVector::ZeroVector,
		const UChaosDestructionProfile* ProfileOverride = nullptr);

	/** 由 ASlashScarManager 复制回调或权威端调用：将最新时间暂停状态应用到本机物理线程与 Niagara 碎屑池。 */
	UE_API void ApplyReplicatedDebrisTimeDilationState(const FChaosDebrisTimeDilationState& NewState);

	/** 返回当前时刻全局碎块的等效时间缩放倍率 [0, 1]（用于 Niagara 同步、小碎块清理与测试断言）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash|TimeDilation")
	UE_API float GetCurrentDebrisTimeScale() const;

	/** 返回当前是否处于碎块时间暂停/慢动作生效状态。 */
	UFUNCTION(BlueprintPure, Category = "Yan|SukunaSlash|TimeDilation")
	UE_API bool IsDebrisTimeDilationActive() const;

	/** 返回当前同步生效的碎块时间暂停状态快照。 */
	const FChaosDebrisTimeDilationState& GetDebrisTimeDilationState() const
	{
		return CurrentDebrisTimeDilationState;
	}

	/** 推进碎块时间暂停的 GameThread 表现同步（Niagara 倍率更新与自动到期收尾，亦供测试确定性推进）。 */
	UE_API void TickDebrisTimeDilation(float DeltaTime);

private:
	struct FDetachedDynamicClusterInfo
	{
		TArray<int32> LeafTransformIndices;
	};

	struct FPendingSmallClusterRemoval
	{
		TWeakObjectPtr<UGeometryCollectionComponent> TargetGCComp;
		TArray<int32> LeafTransformIndices;
		FVector LastTrackedPosition = FVector::ZeroVector;
		FQuat LastTrackedRotation = FQuat::Identity;
		float ElapsedSeconds = 0.0f;
		float PoseSampleElapsedSeconds = 0.0f;
		float SettledElapsedSeconds = 0.0f;
		float FadeElapsedSeconds = 0.0f;
		float DelaySeconds = 1.5f;
		float MaxLifetimeSeconds = 6.0f;
		float FadeDurationSeconds = 0.8f;
		float SettledSpeedThresholdCm = 45.0f;
		int32 MaxAllowedChunks = 10;
		bool bRequiresSettledState = false;
		bool bAutoRemove = true;
		bool bIsFadingOut = false;
		bool bPendingGTStaticOnlyFilter = false;
		bool bHasTrackedPose = false;
		bool bLastSampleSettled = false;
	};

	struct FPendingCutGameThreadResult
	{
		TWeakObjectPtr<AChaosDestructibleActor> TargetActor;
		TWeakObjectPtr<UGeometryCollectionComponent> TargetGCComp;
		TArray<uint32> SeveredEdgePairs;
		TArray<int32> DetachedTransformIndices;
		TArray<FDetachedDynamicClusterInfo> DetachedDynamicClusters;
		FVector PlaneOrigin = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		FVector CutForward = FVector::ForwardVector;
		FVector SeamCenter = FVector::ZeroVector;
		float HalfWidthCm = 150.0f;
		float HalfDepthCm = 150.0f;
		float ShearSlideSpeed = 0.0f;
		float SeparationSpeed = 0.0f;
		float TumbleSpeedRad = 0.0f;
		TEnumAsByte<EPhysicalSurface> SurfaceType = SurfaceType_Default;
		bool bHasPreciseSeamBounds = false;
		bool bFromReplicatedReplay = false;
		bool bDidSplitAnyCluster = false;
		bool bHasSurfaceScar = false;
		FVector ScarLocation = FVector::ZeroVector;
		FVector ScarNormal = FVector::UpVector;
		FVector ScarAxis = FVector::ForwardVector;
		float ScarLengthCm = 200.0f;
		float ScarWidthCm = 46.0f;
	};

	struct FSecondaryDebrisComponentPool
	{
		TArray<TWeakObjectPtr<UNiagaraComponent>> Components;
		int32 NextCursor = 0;
	};

	// 为脱离的动态自由残骸同步 GameThread 静面碰撞过滤并登记自动清理任务，按需启动清理 Ticker
	void RegisterSmallClustersForAutoRemoval(
		UGeometryCollectionComponent* GCComp,
		const TArray<FDetachedDynamicClusterInfo>& DetachedClusters,
		const UChaosDestructionProfile* Profile);

	// 在 GameThread 将指定脱离叶碎块的 GTParticle 形状过滤切换为“仅静态场景表面 + 保留 Visibility 射线”（返回是否全部叶形状已就绪并生效）
	static bool ApplyStaticSurfaceOnlyFilterToGTLeaves(
		UGeometryCollectionComponent* GCComp,
		TConstArrayView<int32> LeafTransformIndices);

	// 在物理线程彻底禁用指定小碎块集及其内部集群父节点，释放 Chaos 碰撞与模拟算力
	void DisableRemovedSmallClusterOnPhysicsThread(
		UGeometryCollectionComponent* GCComp,
		TArray<int32> LeafTransformIndices,
		int32 MaxAllowedChunks);

	// 按需启停小碎块清理 Ticker（无待清理条目时保持零开销）
	void EnsureSmallClusterCleanupTickerActive();
	void StopSmallClusterCleanupTicker();
	bool HandleSmallClusterCleanupTick(float DeltaTime);

	// 获取或创建按 UNiagaraSystem 复用的环形对象池 UNiagaraComponent
	UNiagaraComponent* AcquirePooledDebrisComponent(UNiagaraSystem* DebrisSystem, int32 MaxPoolSize);

	// 校验爆发位置是否在任一本地玩家视点有效距离范围内（无玩家控制器的无头测试环境默认放行）
	bool IsWithinSecondaryDebrisDistance(const FVector& WorldLocation, float MaxDistanceCm) const;

	// 在物理求解器上按需注册切面滑离接触修改回调，并返回可供物理线程安全访问的共享注册表
	TSharedPtr<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> EnsureSlideContactModifier(Chaos::FPBDRigidsSolver* Solver);

	// 在物理求解器上按需注册碎块局部时间暂停回调，并返回可供物理线程安全访问的共享注册表
	TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> EnsureDebrisTimeDilationCallback(Chaos::FPBDRigidsSolver* Solver);

	// 获取当前世界的服务器权威同步时间（无 GameState 时回退 UWorld::GetTimeSeconds）
	double GetAuthoritativeServerWorldTime() const;

	// 将当前时间倍率同步至池化的所有活跃 GPU 二级碎屑 Niagara 组件
	void SyncPooledDebrisTimeDilation(float TimeScale);

	// 按需启停时间暂停 GameThread 同步 Ticker
	void EnsureDebrisTimeDilationTickerActive();
	void StopDebrisTimeDilationTicker();
	bool HandleDebrisTimeDilationTick(float DeltaTime);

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
	TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> DebrisTimeDilationRegistry;
	FChaosDebrisTimeDilationCallback* DebrisTimeDilationCallback = nullptr;
	Chaos::FPBDRigidsSolver* RegisteredTimeDilationSolver = nullptr;
	FChaosDebrisTimeDilationState CurrentDebrisTimeDilationState;
	FTSTicker::FDelegateHandle DebrisTimeDilationTickerHandle;
	int32 NextDebrisTimeFieldId = 1;
	float LastSyncedNiagaraTimeScale = 1.0f;
	TMap<TWeakObjectPtr<UNiagaraSystem>, FSecondaryDebrisComponentPool> PooledDebrisComponents;
	TWeakObjectPtr<UNiagaraComponent> LastDispatchedDebrisComponent;
	TWeakObjectPtr<AActor> DebrisPoolHostActor;
	TArray<FPendingSmallClusterRemoval> PendingSmallClusterRemovals;
	FTSTicker::FDelegateHandle SmallClusterCleanupTickerHandle;
	FTransform LastDispatchedBoxTransform = FTransform::Identity;
	FChaosSecondaryDebrisBurst LastDispatchedSecondaryDebrisBurst;
	uint64 LastDebrisBurstFrameCounter = 0;
	int32 DebrisBurstsThisFrame = 0;
	int32 DispatchedSlashFieldCount = 0;
	int32 DispatchedSecondaryDebrisBurstCount = 0;
	int32 DispatchedGPUPhysicsFieldCount = 0;
	int32 AutoRemovedSmallClusterCount = 0;
};

#undef UE_API
