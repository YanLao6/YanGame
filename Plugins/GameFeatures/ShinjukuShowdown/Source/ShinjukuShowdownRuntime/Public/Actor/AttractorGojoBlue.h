#pragma once

#include "Actor/MoverAttractionActor.h"
#include "AttractorGojoBlue.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UOrbChargeComponent;
class UStaticMeshComponent;
class USoundBase;
class USphereComponent;
class UInputAction;
class UInputMappingContext;
class UAimControlComponent;
class UMoverComponent;

/** 苍：按蓄力快照发射，碰撞捕获 ChaosMover Pawn，结束操控后自主飞行。 */
UCLASS(MinimalAPI)
class AAttractorGojoBlue : public AMoverAttractionActor
{
	GENERATED_BODY()

public:
	UE_API AAttractorGojoBlue();

	/** 服务器发射：属性快照归一化后冻结本次球的配置，不再读取施法者的蓄力属性。 */
	UE_API virtual bool Launch(float ChargeAlpha) override;

	/** 结束操控并保留实际移动方向、速度；不销毁球，也不释放已捕获的 Pawn。 */
	UE_API virtual void ReleaseControl() override;

	virtual bool IsAimControlled() const override { return bLaunched && !bAutonomous; }

	//~Begin AActor Interface
	UE_API virtual void Tick(float DeltaSeconds) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End AActor Interface

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan")
	TObjectPtr<UInputAction> PushAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan")
	TObjectPtr<UInputAction> PullAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan")
	TObjectPtr<UInputMappingContext> ControlMappingContext;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FVector2D MaxSpeedRange = FVector2D(600.0f, 1800.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FVector2D AccelerationRange = FVector2D(1000.0f, 3000.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FVector2D LifetimeRange = FVector2D(5.0f, 12.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FVector2D CollisionRadiusRange = FVector2D(20.0f, 50.0f);

protected:
	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

	//~Begin AMoverAttractionActor Interface
	UE_API virtual float GetAttractRadius_Implementation() const override;
	//~End AMoverAttractionActor Interface

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan")
	TObjectPtr<UStaticMeshComponent> MeshComp;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan")
	TObjectPtr<UOrbChargeComponent> ChargeComponent;

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FVector2D AttractRadiusRange = FVector2D(100.0f, 500.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	FVector2D ScaleRange = FVector2D(0.25f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan")
	TArray<TObjectPtr<USoundBase>> TierSounds;

private:
	UFUNCTION()
	void HandlePawnOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	bool UpdateCapturedMovement(FVector TargetLocation);
	void ReleaseCapturedPawn();

	UPROPERTY(VisibleAnywhere, Category = "Yan")
	TObjectPtr<USphereComponent> CaptureSphere;

	UPROPERTY(Transient)
	TObjectPtr<UAimControlComponent> AimControl;

	TWeakObjectPtr<UMoverComponent> CapturedMover;
	FVector                         FlightVelocity        = FVector::ZeroVector;
	FVector                         FlightDirection       = FVector::ForwardVector;
	float                           MaximumSpeed          = 600.0f;
	float                           FlightAcceleration    = 1000.0f;
	float                           ControlRefreshElapsed = 0.0f;
	uint32                          ControlSequence       = 0;
	bool                            bHasCapturedPawn      = false;

	UPROPERTY(Replicated)
	bool bLaunched = false;

	UPROPERTY(Replicated)
	bool bAutonomous = false;
};

#undef UE_API
