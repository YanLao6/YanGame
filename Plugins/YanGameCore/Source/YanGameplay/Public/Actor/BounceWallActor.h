#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "BounceWallActor.generated.h"


class UAbilitySystemComponent;
class UBoxComponent;
class UGameplayEffect;
class UPrimitiveComponent;

/** 在服务器上把玩家弹回场内，并通过目标 ASC 应用跨墙共享的冷却。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ABounceWallActor : public AActor
{
	GENERATED_BODY()

public:
	ABounceWallActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "BounceWall")
	TObjectPtr<UBoxComponent> TriggerBox;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "BounceWall", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float BounceSpeed = 2200.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "BounceWall", meta = (ClampMin = "0", ClampMax = "89"))
	float UpwardAngleDegrees = 20.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "BounceWall", meta = (ClampMin = "0", ForceUnits = "s"))
	float NoLandingDuration = 0.25f;

	/** 使用 MoverLaunchExecutionCalculation 的击飞效果。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "BounceWall")
	TSubclassOf<UGameplayEffect> BounceLaunchEffect;

	/** 持续时间内向目标授予 CooldownTag 的效果。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "BounceWall")
	TSubclassOf<UGameplayEffect> BounceCooldownEffect;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "BounceWall")
	FGameplayTag CooldownTag;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& Hit);

	FVector ComputeBounceVelocity() const;
	void StartCooldown(UAbilitySystemComponent& TargetASC);
};

