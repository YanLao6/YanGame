#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/GeometryCollectionActor.h"
#include "SukunaSlash/SliceableTargetInterface.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "ChaosDestructibleActor.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UChaosDistanceFieldProxyComponent;
class UChaosDistanceFieldProxyDataAsset;
struct FChaosBreakEvent;

/**
 * 关卡常驻 Chaos 可破坏建筑与街具 Actor。
 *
 * 继承自 AGeometryCollectionActor 并实现 ISliceableTargetInterface：
 * - 平时保持初始网络休眠（DORM_Initial）与碰撞免疫误碎，受击瞬间由权威端唤醒并走 Chaos 原生复制；
 * - BeginPlay 按 AnchorMode 自动锚定底部或四边外框，使普通窄刃斩击可在大墙/摩天楼外墙直接轰出 3D 切缝而不整体倒塌；
 * - 维护逐一级碎块隐藏静态网格距离场代理组件，在切开或破碎时双端本地实时更新 Lumen 与 GPU 距离场，并触发 GPU 二级碎屑；
 * - 特殊技能显式开启断楼权限时，可调用 ReleaseAllStructuralAnchors 解锁锚点以触发整段塔体崩塌。
 */
UCLASS(Blueprintable, MinimalAPI)
class AChaosDestructibleActor : public AGeometryCollectionActor, public ISliceableTargetInterface
{
	GENERATED_BODY()

public:
	UE_API AChaosDestructibleActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin AActor Interface
	UE_API virtual void PreRegisterAllComponents() override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin ISliceableTargetInterface
	UE_API virtual bool CanBeSliced() const override;
	UE_API virtual bool TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash) override;
	//~End ISliceableTargetInterface

	/** 权威端记录一次切口断连事件，通过 FastArray 同步给客户端及晚加入玩家以复现一致的内部集群分裂。 */
	UE_API void RecordAuthoritativeConnectionCut(
		const TArray<uint32>& SeveredEdgePairs,
		const FVector& PlaneOrigin,
		const FVector& PlaneNormal,
		const FVector& CutForward,
		float ShearSlideSpeed,
		float SeparationSpeed,
		float TumbleSpeedRad);

	/** 客户端在 FChaosConnectionCutRecord 复制回调时触发，按序重放新增断边记录。 */
	UE_API void NotifyConnectionCutLogUpdated();

	/** 切口集群分裂产生脱离动态碎块时，通知本 Actor 更新逐块隐藏静态网格距离场代理。 */
	UE_API void NotifyChunksDetachedFromCut(TConstArrayView<int32> DetachedTransformIndices);

	/** 重建本 Actor 的隐藏静态网格距离场代理实例池（在更换 RestCollection 或配置后调用）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|DistanceField")
	UE_API void RebuildDistanceFieldProxies();

	/** 返回逐一级碎块隐藏距离场代理组件。 */
	UChaosDistanceFieldProxyComponent* GetDistanceFieldProxyComponent() const
	{
		return DistanceFieldProxyComponent;
	}

	/** 返回已记录的断连切割次数（供诊断与自动化测试校验）。 */
	int32 GetRecordedConnectionCutCount() const
	{
		return ConnectionCutLog.Items.Num();
	}

	/** 返回只读断连复制日志（供自动化测试模拟客户端重放）。 */
	const FChaosConnectionCutLog& GetConnectionCutLog() const
	{
		return ConnectionCutLog;
	}

	/** 立即依据当前 AnchorMode 与组件包围盒计算并写入 Chaos 锚定框（可在运行期重置锚定时主动调用）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|Chaos")
	UE_API void ApplyStructuralAnchors();

	/** 解除本 Actor 的全部 Chaos 锚定（供特殊断楼技能在切口及以上楼层调用）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|SukunaSlash|Chaos")
	UE_API void ReleaseAllStructuralAnchors();

	/** 计算当前 AnchorMode 在本 Actor 局部空间下生成的锚定盒列表（供锚定执行与自动化测试复用）。 */
	UE_API void ComputeLocalAnchorBoxes(TArray<FBox>& OutLocalBoxes) const;

	/** 返回当前 Actor 所属摩天楼编组标识（非摩天楼部件为 NAME_None）。 */
	FName GetSkyscraperBuildingId() const
	{
		return SkyscraperBuildingId;
	}

	/** 返回本 Actor 当前是否处于结构锚定生效状态。 */
	bool HasAppliedStructuralAnchors() const
	{
		return bStructuralAnchorsApplied;
	}

	/** 结构锚定策略：决定墙体是仅锁底面，还是锁四边外框以支持中段轰出 3D 切缝而不倒塌。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Chaos")
	EChaosDestructibleAnchorMode AnchorMode = EChaosDestructibleAnchorMode::BottomBase;

	/** 自动锚定带厚度（cm）；底部与外围边框均按该厚度向内收缩并自动钳制，防止小物件被整块锁死。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Chaos", meta = (ForceUnits = cm, ClampMin = "5.0", ClampMax = "500.0"))
	float AnchorBandThicknessCm = 65.0f;

	/** 当物体属于某栋摩天楼时填写同栋楼统一标识（如 B1_Sumitomo），供特殊断楼技能按栋定位上层楼段。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Chaos")
	FName SkyscraperBuildingId = NAME_None;

	/** 是否为轻小可穿透街具（树木、护栏、路灯等），允许扇区射线沿刀面深度穿透继续斩向后方墙体。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Chaos")
	bool bAllowSlashRayPenetration = false;

	/** 是否为本 Actor 启用逐一级碎块隐藏静态网格距离场代理。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|DistanceField")
	bool bEnableDistanceFieldProxy = true;

	/** 可选的逐块简化代理网格与近似表面反射材质覆写资产；留空时自动按一级碎块包围盒实例化默认单位盒。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|DistanceField")
	TObjectPtr<UChaosDistanceFieldProxyDataAsset> DistanceFieldProxyDataAsset;

	/** 空间网络剔除距离（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Network", meta = (ForceUnits = cm, ClampMin = "5000.0"))
	float SpatialNetCullDistanceCm = 35000.0f;

protected:
	/** 逐一级碎块隐藏静态网格距离场代理组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash|DistanceField")
	TObjectPtr<UChaosDistanceFieldProxyComponent> DistanceFieldProxyComponent;

	/** 权威端维护并增量复制到各客户端的切口连接断开日志。 */
	UPROPERTY(Replicated)
	FChaosConnectionCutLog ConnectionCutLog;

private:
	// 响应 Chaos 常规碎块断裂事件，同步隐藏对应距离场代理并派发 GPU 二级碎屑
	UFUNCTION()
	void HandleChaosBreakEvent(const FChaosBreakEvent& BreakEvent);

	// 解析本 Actor 破坏物理表面材质类型
	EPhysicalSurface ResolveDestructibleSurfaceType() const;

	// 从 RestCollection 同步断裂阈值与损伤模型，并强制关闭伤害传播以防单刀连锁震碎整块
	void SyncDamageDefaultsFromRestCollection();

	// 客户端按 CutId 顺序重放尚未应用的断连记录
	void ReplayPendingClientConnectionCuts();

	// 计算局部空间用于锚定盒求值的有效包围盒（优先取 RestCollection 几何边界）
	FBox ResolveLocalRestBounds() const;

	int32 NextConnectionCutId = 1;
	int32 LastReplayedClientCutId = 0;
	bool bStructuralAnchorsApplied = false;
};

#undef UE_API
