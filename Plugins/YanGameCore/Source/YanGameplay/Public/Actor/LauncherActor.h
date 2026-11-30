#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "LauncherActor.generated.h"


class APawn;
class UPrimitiveComponent;
class USphereComponent;

UENUM(BlueprintType)
enum class ELauncherMode : uint8
{
	Push,
	Up
};

/** 发射板：蓝图持有组件，Mover 双端仿真负责施力，服务器确认后执行 GameplayCue。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ALauncherActor : public AActor
{
	GENERATED_BODY()

public:
	ALauncherActor();

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Launcher")
	ELauncherMode LaunchMode = ELauncherMode::Push;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher")
	float UpOverride = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher", meta = (EditCondition = "LaunchMode == ELauncherMode::Push", EditConditionHides))
	float Multiplier = 1500.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher", meta = (EditCondition = "LaunchMode == ELauncherMode::Push", EditConditionHides))
	bool bUseTarget = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher", meta = (MakeEditWidget, EditCondition = "bUseTarget && LaunchMode == ELauncherMode::Push", EditConditionHides))
	FVector Target = FVector(150.0, 0.0, 0.0);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher", meta = (ForceUnits = "cm/s"))
	float MinimumVerticalVelocityAllowed = -450.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher")
	bool bDoNotActivateOnFallEntry = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Launcher")
	FGameplayTag ActivateCueTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher|Visual")
	FLinearColor LightColor = FLinearColor(0.f, 0.f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher|Visual")
	float LightIntensity = 60.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher|Visual")
	float LightAttenuation = 250.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher|Visual")
	float GlowIntensity = 15.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Launcher|Visual")
	float SphereRadius = 100.f;

protected:
	//~Begin AActor Interface
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& Hit);

	UFUNCTION()
	void HandleLaunchApplied(APawn* TargetPawn, int32 TriggerId, int32 RequestId);

	TWeakObjectPtr<USphereComponent> BoundSphere;
	int32 RegisteredTriggerId = 0;
};

