#pragma once

#include "GeometryCollection/GeometryCollectionActor.h"
#include "DestructibleProjectile.generated.h"


class UPrimitiveComponent;
struct FChaosPhysicsCollisionInfo;

/** 由 Chaos 模拟飞行、撞击和碎裂的 Geometry Collection 投射物。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMECUTTING_API ADestructibleProjectile : public AGeometryCollectionActor
{
	GENERATED_BODY()

public:
	ADestructibleProjectile();

	/** 沿 Direction 以 Speed（cm/s）发射，只接受一次有效发射。 */
	UFUNCTION(BlueprintCallable, Category = "Projectile")
	void Launch(FVector Direction, float Speed);

	/** 首次有效撞击后通知蓝图。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Projectile")
	void OnProjectileImpact(UPrimitiveComponent* HitComponent, FVector ImpactLocation, FVector ImpactNormal);
	virtual void OnProjectileImpact_Implementation(UPrimitiveComponent* HitComponent, FVector ImpactLocation, FVector ImpactNormal);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile")
	float LifeSpanAfterLaunch = 8.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile")
	bool bUseGravity = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile")
	float SpinDegreesPerSecond = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile|Impact")
	float ImpactImpulseThreshold = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile|Impact")
	bool bShatterOnImpact = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile|Impact", meta = (EditCondition = "bShatterOnImpact"))
	float ImpactStrain = 5000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Projectile|Impact", meta = (EditCondition = "bShatterOnImpact"))
	float ImpactStrainRadius = 50.0f;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void HandlePhysicsCollision(const FChaosPhysicsCollisionInfo& CollisionInfo);

	bool bLaunched = false;
	bool bImpacted = false;
};

