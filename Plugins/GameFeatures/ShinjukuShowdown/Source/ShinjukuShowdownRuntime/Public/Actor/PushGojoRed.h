#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PushGojoRed.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class USphereComponent;
class UProjectileMovementComponent;
class UMoverComponent;
class APawn;

/** 赫的服务器裁决投射物；命中后附着目标并暂时取消其重力。 */
UCLASS(MinimalAPI)
class APushGojoRed : public AActor
{
	GENERATED_BODY()

public:
	UE_API APushGojoRed();

	/** 从指定位置沿视线发射。仅服务器调用。 */
	UE_API void Launch(const FVector& Location, const FVector& Direction);

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Red")
	float FlightSpeed = 2000.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Red")
	float PushSpeed = 4000.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Red")
	float NoGravityDuration = 2.0f;

protected:
	//~Begin AActor Interface
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

private:
	UFUNCTION()
	void HandleHit(UPrimitiveComponent* HitComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit);

	UFUNCTION()
	void OnRep_AffectedPawn();

	UPROPERTY(VisibleAnywhere, Category = "Yan|Red")
	TObjectPtr<USphereComponent> Collision;

	UPROPERTY(VisibleAnywhere, Category = "Yan|Red")
	TObjectPtr<UProjectileMovementComponent> ProjectileMovement;

	UPROPERTY(ReplicatedUsing = OnRep_AffectedPawn)
	TObjectPtr<APawn> AffectedPawn;

	TWeakObjectPtr<UMoverComponent> AffectedMover;
	bool                            bHasGravityLease = false;
};

#undef UE_API
