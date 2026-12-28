#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SukunaSlash/SliceableTargetInterface.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SliceableBuildingActor.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class ASliceableBuildingPieceActor;
class UDynamicMeshComponent;
class UMaterialInterface;
class USliceableBuildingProfile;
class UStaticMesh;

/**
 * 可被宿傩斩击的建筑物权威根 Actor。
 *
 * 初始根据静态网格 SourceStaticMesh（需开启 bAllowCPUAccess）或默认盒体构建局部封闭流形，
 * 持有锚定地基部分的 UDynamicMeshComponent、通过 FSliceOperationLog 向客户端同步切割指令，
 * 并统一调度服务端/客户端双端后台异步切割、活跃 Interactive 大块刚体以及纯客户端无碰撞 Debris 碎屑表现。
 */
UCLASS(Blueprintable, MinimalAPI)
class ASliceableBuildingActor : public AActor, public ISliceableTargetInterface
{
	GENERATED_BODY()

public:
	UE_API ASliceableBuildingActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin AActor Interface
	UE_API virtual void OnConstruction(const FTransform& Transform) override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void Tick(float DeltaSeconds) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin ISliceableTargetInterface Interface
	UE_API virtual bool CanBeSliced() const override;
	UE_API virtual ASliceableBuildingActor* GetOwningBuilding() const override;
	UE_API virtual int32 GetSlicePieceId() const override;
	UE_API virtual bool TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash) override;
	//~End ISliceableTargetInterface Interface

	/** 由建筑本身或其子块 ASliceableBuildingPieceActor 转发调用，在权威端对指定 PieceId 提交有界切割。 */
	UE_API bool SubmitWorldSliceForPiece(int32 TargetPieceId, const FWorldBoundedSlash& WorldSlash);

	/** 客户端由 FSliceOperationRecord 回调驱动，按顺序异步重放服务端已确认的切割指令。 */
	UE_API void NotifyOperationLogUpdated();

	/** 供 ASliceableBuildingPieceActor 在客户端认领其对应 PieceId 的确定性本地几何与碰撞。 */
	UE_API bool TryProvideClientPieceGeometry(int32 InPieceId, ASliceableBuildingPieceActor* PieceActor);

	/**
	 * 由全局破坏管理器在按需实体化（Lazy Promotion）并完成后台首刀试切后直接初始化并提交结果。
	 *
	 * 避免试切成功后二次重复求切，同时将源网格、组件覆写材质与配置资产作为初始属性同步至客户端。
	 */
	UE_API bool InitializeFromPromotedSlice(
		UStaticMesh* InSourceStaticMesh,
		const TArray<UMaterialInterface*>& InOverrideMaterials,
		USliceableBuildingProfile* InProfile,
		const FBoundedSliceRequest& FirstQuantizedRequest,
		TArray<FSlicedPieceResult>&& FirstSliceResults);

	/** 仅在测试或同步调用点使用：在当前线程立即基于自定义盒体初始化建筑（无需 StaticMesh 资产）。 */
	UE_API void InitializeProceduralBoxForTest(const FVector& HalfExtents, USliceableBuildingProfile* InProfile);

	/** 仅在测试或同步调用点使用：在当前线程立即基于自定义动态网格初始化建筑。 */
	UE_API void InitializeProceduralMeshForTest(
		UE::Geometry::FDynamicMesh3&& InBaseMesh,
		USliceableBuildingProfile* InProfile);

	/** 获取锚定底座组件。 */
	UDynamicMeshComponent* GetAnchoredMeshComponent() const
	{
		return AnchoredMeshComponent;
	}

	/** 返回当前生效的切割指令数量。 */
	int32 GetAppliedOperationCount() const
	{
		return OperationLog.Items.Num();
	}

	/** 返回当前所有存活的 Interactive 脱离地基刚体子块（用于验证与预算管理）。 */
	UE_API void GetActiveDynamicPieces(TArray<ASliceableBuildingPieceActor*>& OutPieces) const;

	/** 返回当前客户端视觉 Debris 碎屑数量。 */
	int32 GetActiveDebrisVisualCount() const
	{
		return ActiveDebrisItems.Num();
	}

	/** 返回客户端已重放完成的最新操作序号。 */
	int32 GetLastReplayedClientOperationId() const
	{
		return LastReplayedClientOperationId;
	}

	/** 获取当前生效的配置资产（未显式指定时使用默认 CDO 兜底）。 */
	UE_API const USliceableBuildingProfile* GetEffectiveProfile() const;

	/** 是否使用后台工作线程异步求解切割（实战默认开启以消除主线程卡顿，单测可关以同步验证）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Runtime")
	bool bUseAsyncSlicing = true;

	/** 建筑原始静态网格（必须开启 Allow CPU Access 且尽量为封闭流形）；留空时回退为 DefaultBoxHalfExtents 盒体。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, ReplicatedUsing = OnRep_ReplicatedSourceSetup, Category = "Yan|SukunaSlash|Building")
	TObjectPtr<UStaticMesh> SourceStaticMesh;

	/** 运行时按需实体化继承自原组件的覆写材质列表（按槽索引覆写静态网格默认材质）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, ReplicatedUsing = OnRep_ReplicatedSourceSetup, Category = "Yan|SukunaSlash|Building")
	TArray<TObjectPtr<UMaterialInterface>> OverrideExteriorMaterials;

	/** SourceStaticMesh 未配置时用于快速搭建测试建筑的盒体半尺寸（cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Building")
	FVector DefaultBoxHalfExtents = FVector(250.0, 250.0, 600.0);

	/** 外立面默认材质（SourceStaticMesh 留空时用于盒体 Slot 0）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|SukunaSlash|Building")
	TObjectPtr<UMaterialInterface> DefaultExteriorMaterial;

	/** 建筑切割阈值、锚定高度、截面材质与物理表现配置资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, ReplicatedUsing = OnRep_ReplicatedSourceSetup, Category = "Yan|SukunaSlash|Building")
	TObjectPtr<USliceableBuildingProfile> BuildingProfile;

	/** 脱离地基大块刚体生成的 Actor 类；留空时默认使用 ASliceableBuildingPieceActor。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|SukunaSlash|Building")
	TSubclassOf<ASliceableBuildingPieceActor> PieceActorClass;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash")
	TObjectPtr<UDynamicMeshComponent> AnchoredMeshComponent;

	/** 服务器权威维护并增量复制到所有客户端的确定性切割日志。 */
	UPROPERTY(Replicated)
	FSliceOperationLog OperationLog;

	UFUNCTION()
	UE_API void OnRep_ReplicatedSourceSetup();

private:
	// 运行时缓存的单个可切割块数据（仅对仍处于 Interactive 级的活跃块保留）
	struct FActivePieceState
	{
		int32 PieceId = INDEX_NONE;
		int32 Generation = 0;
		bool bIsAnchored = false;
		double VolumeCm3 = 0.0;
		UE::Geometry::FDynamicMesh3 Mesh;
		FKAggregateGeom ConvexCollision;
		TWeakObjectPtr<ASliceableBuildingPieceActor> DynamicActor;
	};

	// 排队等待执行的权威切割请求
	struct FPendingServerSlice
	{
		int32 TargetPieceId = INDEX_NONE;
		FWorldBoundedSlash WorldSlash;
	};

	// 纯客户端无碰撞 Debris 视觉飞散条目
	struct FClientDebrisVisual
	{
		TObjectPtr<UDynamicMeshComponent> MeshComp = nullptr;
		FVector Velocity = FVector::ZeroVector;
		FRotator AngularVelocity = FRotator::ZeroRotator;
		float RemainingLifeSeconds = 0.0f;
		float TotalLifeSeconds = 1.0f;
	};

	// 客户端等待认领的切块缓存（应对切割日志早于 PieceActor 复制到达的乱序）
	struct FPendingClientPieceGeometry
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		FKAggregateGeom ConvexCollision;
		float MassKg = 100.0f;
	};

	// 后台线程客户端单条重放结果包
	struct FClientAsyncOperationOutcome
	{
		FSliceOperationRecord Record;
		FTransform SourceWorldTransform = FTransform::Identity;
		bool bCutSucceeded = false;
		TArray<FSlicedPieceResult> Results;
	};

	// 从 SourceStaticMesh 或默认盒体构建初始拓扑、材质列表与地基参考参数
	bool InitializeBaseBuildingMesh();

	// 公共初始化核心：基于外部或构建好的 BaseMesh 建立材质表、地基锚定与根状态
	bool FinalizeBaseBuildingMesh(UE::Geometry::FDynamicMesh3&& BaseMesh);

	// 按生效 Profile 应用空间相关性或全图相关设置
	void ApplyNetworkRelevancyFromProfile();

	// 构建含截面材质在内的完整材质数组，返回截面材质槽索引
	int32 BuildMaterialSet(TArray<UMaterialInterface*>& OutMaterials) const;

	// 开始执行队列中的下一条权威切割请求
	void PumpNextPendingServerSlice();

	// 在主线程提交一条已完成求解的权威切割结果
	void CommitServerSliceResult(
		int32 SourcePieceId,
		const FBoundedSliceRequest& QuantizedRequest,
		const FTransform& SourceWorldTransform,
		TArray<FSlicedPieceResult>&& Results);

	// 客户端按 OperationId 顺序调度未应用的日志重放（支持后台异步批量计算）
	void ReplayPendingClientOperations();

	// 客户端单条结果提交至主线程组件与待认领几何表
	void CommitClientOperationOutcome(
		const FSliceOperationRecord& Record,
		const FTransform& SourceWorldTransform,
		TArray<FSlicedPieceResult>&& Results,
		bool bIsFastForwardReplay);

	// 纯客户端生成一个无碰撞、不可再斩击的 Debris 视觉飞散组件
	void SpawnClientDebrisVisual(
		UE::Geometry::FDynamicMesh3&& DebrisMesh,
		const FTransform& SourceWorldTransform,
		const FBoundedSliceRequest& Request,
		const FVector& LocalCenter);

	// 当脱离地基大块数量超过单建筑预算时淘汰最早休眠的小块
	void EnforceActiveDynamicPieceBudget();

	// 计算指定块的世界变换（锚定块取建筑根变换，动态块取对应 PieceActor 变换）
	bool GetPieceWorldTransform(int32 InPieceId, FTransform& OutTransform) const;

	// 根据块体积和配置密度估算刚体质量（kg）
	float ComputePieceMassKg(double VolumeCm3) const;

	// 同步锚定组件显示与碰撞状态
	void ApplyAnchoredPieceToRootComponent(const FActivePieceState& AnchoredState);

	// 清理已不存在锚定块时的根组件显示与碰撞
	void ClearAnchoredRootComponent();

	// 更新或停止 Debris 视觉模拟 Tick
	void RefreshDebrisTickEnabled();

	TMap<int32, FActivePieceState> ActivePieces;
	TMap<int32, FPendingClientPieceGeometry> PendingClientPieces;
	TMap<int32, TWeakObjectPtr<ASliceableBuildingPieceActor>> WaitingClientPieceActors;
	TArray<FPendingServerSlice> PendingServerSlices;
	TArray<FClientDebrisVisual> ActiveDebrisItems;
	TArray<TObjectPtr<UMaterialInterface>> CachedMaterials;

	int32 AnchoredPieceId = 0;
	int32 NextPieceId = 1;
	int32 NextOperationId = 1;
	int32 LastReplayedClientOperationId = 0;
	int32 CapMaterialID = 1;

	double AnchorBaseZ = 0.0;
	double ReferenceBaseAreaCm2 = 1.0;

	bool bBaseMeshInitialized = false;
	bool bServerSliceInFlight = false;
	bool bClientReplayInFlight = false;
};

#undef UE_API
