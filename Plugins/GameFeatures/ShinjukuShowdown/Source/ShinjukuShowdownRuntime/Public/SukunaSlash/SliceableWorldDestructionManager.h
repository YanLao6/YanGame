#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SliceableWorldDestructionManager.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class ASliceableBuildingActor;
class ASliceableBuildingPieceActor;
class UDecalComponent;
class UDynamicMeshComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UPrimitiveComponent;
class USliceableBuildingProfile;
class USliceableWorldProfile;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * 大地图全场景宿傩斩击分层破坏权威管理器。
 *
 * 全关卡仅需放置一个本 Actor（替代上千个常驻复制建筑），统一驱动：
 * - Tier 1：StaticMesh / ISM 按需异步试切与实体化（超尺寸或未切穿则无损保留原静态物体并留斩痕贴图）
 * - Tier 2：摩天楼普通斩击留斩痕贴图，仅特殊技能显式授权时触发整段上层塔体联动隐藏与错位滑落坍塌
 * - Tier 3：轻小街具与日漫榉树客户端后台双半劈砍（残桩留原地 + 上半截按刀面飞散）
 * - Tier 4：地面/道路/桥梁/远景持久化池化宿傩斩痕 Decal 与碎石视觉
 * - 全局活跃动态刚体硬上限淘汰护栏
 */
UCLASS(Blueprintable, MinimalAPI)
class ASliceableWorldDestructionManager : public AActor
{
	GENERATED_BODY()

public:
	UE_API ASliceableWorldDestructionManager(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 查找指定世界中当前活跃的全局破坏管理器（无则返回 nullptr）。 */
	static UE_API ASliceableWorldDestructionManager* FindInWorld(const UWorld* World);

	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void Tick(float DeltaSeconds) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	/** 按当前配置解析命中的场景组件所属破坏层级。 */
	UE_API ESliceSurfaceTier ClassifyHitComponent(
		const UPrimitiveComponent* HitComponent,
		const USliceableBuildingProfile*& OutProfileOverride) const;

	/**
	 * 权威端统一受理来自 UGameplayAbility_SukunaSlash 对普通世界静态体/ISM 实例的命中提交。
	 *
	 * @param HitComponent 命中的静态或实例化网格组件
	 * @param InstanceIndex ISM 实例索引（普通 StaticMeshComponent 传 INDEX_NONE）
	 * @param WorldSlash 世界空间有界斩击参数（含 ChargeAlpha）
	 * @param ImpactPoint 射线入射点
	 * @param ImpactNormal 入射表面法线
	 * @return true 表示已受理并触发对应层级破坏或斩痕
	 */
	UE_API bool HandleWorldComponentSlash(
		UPrimitiveComponent* HitComponent,
		int32 InstanceIndex,
		const FWorldBoundedSlash& WorldSlash,
		const FVector& ImpactPoint,
		const FVector& ImpactNormal);

	/** 权威端在不可切表面或未切穿墙面直接记入一条同步斩痕 Decal。 */
	UE_API void RecordSurfaceScar(
		const FVector& ScarLocation,
		const FVector& SurfaceNormal,
		const FVector& SlashDirection,
		float ScarLengthCm,
		float ScarWidthCm);

	/** 由 ASliceableBuildingActor 在生成动态刚体子块时登记，执行全图活跃刚体硬上限淘汰。 */
	UE_API void RegisterGlobalDynamicPiece(ASliceableBuildingPieceActor* PieceActor);

	/** 当 ASliceableBuildingActor 通过本管理器按需生成时登记，纳入全图实体化预算管理。 */
	UE_API void RegisterPromotedBuilding(ASliceableBuildingActor* BuildingActor);

	/** 客户端由 FWorldDestructionEventRecord 复制回调触发，按序重放新增破坏事件。 */
	UE_API void NotifyDestructionLogUpdated();

	/** 获取生效的世界破坏配置资产（未指定时回退默认 CDO）。 */
	UE_API const USliceableWorldProfile* GetEffectiveProfile() const;

	/** 判断指定世界静态目标/实例当前是否已被破坏隐藏。 */
	UE_API bool IsTargetHidden(const UPrimitiveComponent* TargetComp, int32 InstanceIndex) const;

	/** 返回当前已记录的全局破坏事件总数。 */
	int32 GetDestructionEventCount() const
	{
		return DestructionLog.Items.Num();
	}

	/** 返回当前池化活跃的斩痕 Decal 数量。 */
	int32 GetActiveSlashScarCount() const
	{
		return ActiveScarDecals.Num();
	}

	/** 返回当前全图追踪中的存活动态刚体子块数量。 */
	UE_API int32 GetGlobalActiveDynamicPieceCount() const;

	/** 返回当前正在演出的摩天楼坍塌塔体数量。 */
	int32 GetActiveCollapsingTowerCount() const
	{
		return ActiveCollapsingTowers.Num();
	}

	/** 返回当前客户端 Tier 3 轻小残桩数量。 */
	int32 GetActiveCosmeticStumpCount() const
	{
		return ActiveCosmeticStumps.Num();
	}

	/** 返回当前客户端 Tier 3 飞散半截数量。 */
	int32 GetActiveCosmeticFlyingCount() const
	{
		return ActiveCosmeticFlyingItems.Num();
	}

	/** 大地图四级破坏配置数据资产（在关卡细节面板中绑定，C++ 零硬编码）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|World")
	TObjectPtr<USliceableWorldProfile> WorldProfile;

	/** 按需实体化 Tier 1/2 建筑时使用的 Actor 类；留空默认 ASliceableBuildingActor。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|World")
	TSubclassOf<ASliceableBuildingActor> SliceableBuildingClass;

	/** 是否使用后台线程异步试切与客户端轻小劈砍（实战开启，自动化测试可关以同步验证）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Runtime")
	bool bUseAsyncProcessing = true;

protected:
	/** 服务端权威维护并增量复制到所有客户端的全局破坏事件日志。 */
	UPROPERTY(Replicated)
	FWorldDestructionLog DestructionLog;

private:
	struct FTargetInstanceKey
	{
		TWeakObjectPtr<UPrimitiveComponent> Component;
		int32 InstanceIndex = INDEX_NONE;

		bool operator==(const FTargetInstanceKey& Other) const
		{
			return Component == Other.Component && InstanceIndex == Other.InstanceIndex;
		}

		friend uint32 GetTypeHash(const FTargetInstanceKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Component), GetTypeHash(Key.InstanceIndex));
		}
	};

	struct FHiddenSourceBackup
	{
		FTransform OriginalWorldTransform = FTransform::Identity;
		ECollisionEnabled::Type OriginalCollision = ECollisionEnabled::QueryAndPhysics;
		bool bWasInstanced = false;
	};

	struct FCosmeticFlyingVisual
	{
		TObjectPtr<UDynamicMeshComponent> MeshComp = nullptr;
		FVector Velocity = FVector::ZeroVector;
		FRotator AngularVelocity = FRotator::ZeroRotator;
		FVector BaseScale = FVector::OneVector;
		float RemainingLifeSeconds = 0.0f;
		float TotalLifeSeconds = 1.0f;
	};

	struct FCollapsingTowerVisual
	{
		TObjectPtr<USceneComponent> PivotRoot = nullptr;
		TArray<TObjectPtr<UPrimitiveComponent>> AttachedComponents;
		FVector PivotWorldLocation = FVector::ZeroVector;
		FVector SlideVelocity = FVector::ZeroVector;
		FVector TipAxis = FVector::RightVector;
		float GravityAccel = 680.0f;
		float SlideDelayRemaining = 0.0f;
		float ElapsedAfterSlide = 0.0f;
		float TotalLifeSeconds = 10.0f;
		float GroundStopZ = -2000.0f;
		float CurrentTipAngleDeg = 0.0f;
		bool bHitGround = false;
	};

	// 从命中组件构造跨端稳定目标句柄
	static FWorldSliceTargetRef MakeTargetRef(const UPrimitiveComponent* Component, int32 InstanceIndex);

	// 根据跨端目标句柄在当前世界解析出对应的静态或实例化组件
	static UPrimitiveComponent* ResolveTargetComponent(const FWorldSliceTargetRef& TargetRef);

	// 原地隐藏静态组件或单个 ISM/HISM 实例（不修改 ISM 实例索引顺序，且立即关闭单实例碰撞）
	bool HideSourceTarget(UPrimitiveComponent* TargetComp, int32 InstanceIndex);

	// 恢复已隐藏的静态组件或单个 ISM/HISM 实例
	bool RestoreSourceTarget(UPrimitiveComponent* TargetComp, int32 InstanceIndex);

	// 获取静态组件或指定 ISM 实例的世界变换与 StaticMesh
	static bool ExtractTargetMeshAndTransform(
		const UPrimitiveComponent* TargetComp,
		int32 InstanceIndex,
		const UStaticMesh*& OutStaticMesh,
		FTransform& OutWorldTransform,
		TArray<UMaterialInterface*>& OutMaterials);

	// 处理 Tier 1 静态体/ISM 按需异步试切与实体化
	bool SubmitTier1LazySlice(
		UPrimitiveComponent* HitComponent,
		int32 InstanceIndex,
		const FWorldBoundedSlash& WorldSlash,
		const FVector& ImpactPoint,
		const FVector& ImpactNormal,
		const USliceableBuildingProfile* ProfileOverride);

	// 完成 Tier 1 试切回调：有效则正式隐藏原物并生成可再斩建筑，无效则仅落斩痕零副作用
	void CompleteTier1DryRunSlice(
		UPrimitiveComponent* TargetComp,
		int32 InstanceIndex,
		const UStaticMesh* SourceMesh,
		const FTransform& WorldTransform,
		const TArray<UMaterialInterface*>& OverrideMaterials,
		const USliceableBuildingProfile* Profile,
		const FBoundedSliceRequest& QuantizedRequest,
		const FVector& ImpactPoint,
		const FVector& ImpactNormal,
		const FWorldBoundedSlash& OriginalSlash,
		bool bCutSucceeded,
		TArray<FSlicedPieceResult>&& Results);

	// 处理 Tier 2 摩天楼命中：普通斩击留斩痕贴图，仅授权特殊技能触发整段上层塔体滑落坍塌
	bool SubmitTier2SkyscraperSlash(
		UPrimitiveComponent* HitComponent,
		int32 InstanceIndex,
		const FWorldBoundedSlash& WorldSlash,
		const FVector& ImpactPoint,
		const FVector& ImpactNormal,
		const USliceableBuildingProfile* ProfileOverride);

	// 在服务端或客户端确定性执行摩天楼某切面以上的整段塔体联动隐藏与滑落演出
	void ExecuteSkyscraperCollapseEvent(const FWorldDestructionEventRecord& Record, bool bIsFastForwardReplay);

	// 处理 Tier 3 轻小街具与植被：服务端记录事件，客户端执行双半劈开
	bool SubmitTier3CosmeticPropSlash(
		UPrimitiveComponent* HitComponent,
		int32 InstanceIndex,
		const FWorldBoundedSlash& WorldSlash);

	// 客户端执行单条 Tier 3 轻小劈砍（支持异步或同步）
	void ExecuteCosmeticPropSplitEvent(const FWorldDestructionEventRecord& Record, bool bIsFastForwardReplay);

	// 提交 Tier 3 劈砍网格产出为残桩与飞散抛体组件
	void CommitCosmeticSplitVisuals(
		const FTransform& SourceWorldTransform,
		const FWorldDestructionEventRecord& Record,
		const TArray<UMaterialInterface*>& Materials,
		bool bIsFastForwardReplay,
		FCosmeticSplitResult&& SplitResult);

	// 在客户端放置一条池化宿傩斩痕 Decal
	void SpawnPooledSlashScarDecal(const FWorldDestructionEventRecord& Record);

	// 追加权威破坏事件并标记 FastArray 脏
	FWorldDestructionEventRecord& AppendDestructionEvent(EWorldDestructionEventType EventType);

	// 客户端按 EventId 顺序重放尚未应用的破坏日志
	void ReplayPendingClientEvents();

	// 执行单条同步日志记录
	void ApplySingleDestructionEvent(const FWorldDestructionEventRecord& Record, bool bIsFastForwardReplay);

	// 强制执行全局活跃动态刚体上限，淘汰最早生成的动态大块
	void EnforceGlobalDynamicPieceBudget();

	// 强制执行全图按需实体化建筑上限
	void EnforceGlobalPromotedBuildingBudget();

	// 强制执行 Tier 3 残桩与飞散体数量上限
	void EnforceCosmeticVisualBudgets();

	// 驱动飞散体与坍塌塔体 Tick 的按需开关
	void RefreshVisualTickEnabled();

	TMap<FTargetInstanceKey, FHiddenSourceBackup> HiddenSources;
	TSet<FTargetInstanceKey> InFlightTier1Targets;

	TArray<TWeakObjectPtr<ASliceableBuildingPieceActor>> TrackedGlobalDynamicPieces;
	TArray<TWeakObjectPtr<ASliceableBuildingActor>> TrackedPromotedBuildings;

	TArray<TObjectPtr<UDecalComponent>> ActiveScarDecals;
	int32 NextScarPoolIndex = 0;

	TArray<TObjectPtr<UDynamicMeshComponent>> ActiveCosmeticStumps;
	TArray<FCosmeticFlyingVisual> ActiveCosmeticFlyingItems;
	TArray<FCollapsingTowerVisual> ActiveCollapsingTowers;

	int32 NextEventId = 1;
	int32 LastReplayedClientEventId = 0;
};

#undef UE_API
