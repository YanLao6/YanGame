#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SukunaSlash/SliceableTargetInterface.h"

#include "SliceableBuildingPieceActor.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class ASliceableBuildingActor;
class UDynamicMeshComponent;
class UMaterialInterface;

/**
 * 建筑被斩下并脱离地基的 Interactive 级动态大块刚体。
 *
 * 不在网络上传输任何网格顶点；仅复制归属建筑与权威 PieceId，
 * 客户端向归属建筑认领确定性重放出的局部网格与简化凸包，并复用 Chaos PredictiveInterpolation 同步刚体运动。
 * 落地休眠后切入 DORM_DormantAll 降低网络带宽，且保留 ISliceableTargetInterface 支持继续递归斩击。
 */
UCLASS(MinimalAPI)
class ASliceableBuildingPieceActor : public AActor, public ISliceableTargetInterface
{
	GENERATED_BODY()

public:
	UE_API ASliceableBuildingPieceActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	//~Begin ISliceableTargetInterface Interface
	UE_API virtual bool CanBeSliced() const override;
	UE_API virtual ASliceableBuildingActor* GetOwningBuilding() const override;
	UE_API virtual int32 GetSlicePieceId() const override;
	UE_API virtual bool TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash) override;
	//~End ISliceableTargetInterface Interface

	/** 由归属建筑在服务端生成后立即调用，绑定归属关系、网格数据、凸包碰撞与初始滑落速度。 */
	UE_API void InitializeFromSliceResult(
		ASliceableBuildingActor* InOwningBuilding,
		int32 InPieceId,
		UE::Geometry::FDynamicMesh3&& InMesh,
		const FKAggregateGeom& InConvexCollision,
		const TArray<UMaterialInterface*>& InMaterials,
		float InMassKg,
		const FVector& InInitialLinearVelocity,
		const FVector& InInitialAngularVelocity,
		float InSlideDelaySeconds);

	/** 客户端在确定性重放产出对应 PieceId 网格后调用，将几何与凸包挂载到本刚体组件。 */
	UE_API void ApplyReplicatedGeometry(
		const UE::Geometry::FDynamicMesh3& InMesh,
		const FKAggregateGeom& InConvexCollision,
		const TArray<UMaterialInterface*>& InMaterials,
		float InMassKg);

	/** 本块被再次斩击替换前调用：立即禁用碰撞与可斩击资格并安排销毁。 */
	UE_API void MarkConsumedBySubSlice();

	/** 返回承载渲染与 Chaos 凸包碰撞的动态网格组件。 */
	UDynamicMeshComponent* GetDynamicMeshComponent() const
	{
		return PieceMeshComponent;
	}

	/** 供外部或测试查询当前是否已激活物理模拟。 */
	bool IsPhysicsActivated() const
	{
		return bPhysicsActivated;
	}

	/** 为可斩击 Interactive 建筑块配置统一阻挡碰撞（显式阻挡 Pawn、Weapon 与 Visibility）。 */
	static UE_API void ConfigureInteractiveBuildingCollision(UDynamicMeshComponent& MeshComponent);

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|SukunaSlash")
	TObjectPtr<UDynamicMeshComponent> PieceMeshComponent;

	UPROPERTY(ReplicatedUsing = OnRep_PieceIdentity)
	TObjectPtr<ASliceableBuildingActor> OwningBuilding;

	UPROPERTY(ReplicatedUsing = OnRep_PieceIdentity)
	int32 PieceId = INDEX_NONE;

	UPROPERTY(ReplicatedUsing = OnRep_PhysicsActivated)
	bool bPhysicsActivated = false;

	UFUNCTION()
	UE_API void OnRep_PieceIdentity();

	UFUNCTION()
	UE_API void OnRep_PhysicsActivated();

	UFUNCTION()
	UE_API void HandleComponentSleep(UPrimitiveComponent* SleepingComponent, FName BoneName);

	UFUNCTION()
	UE_API void HandleComponentWake(UPrimitiveComponent* WakingComponent, FName BoneName);

private:
	// 居合停顿结束后启用 Chaos 刚体模拟并注入沿切面的剪切滑落速度
	void ActivatePhysicsAndApplyImpulse();

	// 尝试向归属建筑认领已重放好的本地网格（处理 Actor 复制早于切割日志到达的乱序场景）
	void TryBindLocalGeometryFromBuilding();

	// 应用网格、材质、凸包与质量到动态网格组件
	void ApplyMeshAndCollisionInternal(
		const UE::Geometry::FDynamicMesh3& InMesh,
		const FKAggregateGeom& InConvexCollision,
		const TArray<UMaterialInterface*>& InMaterials,
		float InMassKg);

	FVector PendingLinearVelocity = FVector::ZeroVector;
	FVector PendingAngularVelocity = FVector::ZeroVector;
	FTimerHandle SlideDelayTimerHandle;
	bool bConsumedBySubSlice = false;
	bool bGeometryApplied = false;
};

#undef UE_API
