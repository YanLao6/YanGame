#pragma once

#include "GeometryCollection/GeometryCollectionActor.h"
#include "SliceableCollectionActor.generated.h"


struct FChaosPhysicsCollisionInfo;

/** 对预破碎的 Geometry Collection 施加平面应变，不改变几何拓扑。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMECUTTING_API ASliceableCollectionActor : public AGeometryCollectionActor
{
	GENERATED_BODY()

public:
	ASliceableCollectionActor();

	/** 以 ImpactDirection 为轴，把刀刃旋转 AngleDegrees 后在撞击点斩击。 */
	UFUNCTION(BlueprintCallable, Category = "Slice")
	void SliceByAngle(FVector WorldImpactPoint, FVector ImpactDirection, float AngleDegrees);

	/** 沿给定的世界空间平面施加切割带。 */
	UFUNCTION(BlueprintCallable, Category = "Slice")
	void SliceByPlane(FVector WorldOrigin, FVector WorldNormal);

	/** 切割带提交后通知蓝图；实际断裂由 Chaos 求解器决定。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Slice")
	void OnSliced(FVector SliceOrigin, FVector SliceNormal);
	virtual void OnSliced_Implementation(FVector SliceOrigin, FVector SliceNormal);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice")
	float SliceAngleDegrees = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice", meta = (ClampMin = "0.1"))
	float SliceHalfThickness = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice", meta = (ClampMin = "0"))
	float SliceStrain = 100000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice", meta = (ClampMin = "0", ClampMax = "1"))
	float BreakDamagePropagationFactor = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice")
	bool bDisableCollisionDamage = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice", meta = (ClampMin = "0"))
	float ReleaseRadius = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice|Impact", meta = (ClampMin = "0"))
	float ImpactImpulseThreshold = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice|Impact")
	int32 MaxSliceCount = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice|Debug")
	bool bDrawDebugSlice = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Slice|Debug", meta = (EditCondition = "bDrawDebugSlice"))
	float DebugSliceExtent = 100.0f;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void HandlePhysicsCollision(const FChaosPhysicsCollisionInfo& CollisionInfo);

	static FVector ComputeSliceNormal(FVector ImpactDirection, float AngleDegrees);
	void ReportSliceCoverage(UGeometryCollectionComponent& Collection, FVector WorldOrigin, FVector PlaneNormal) const;

	int32 SliceCount = 0;
};

