#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LoadoutNodeActor.generated.h"


class USphereComponent;
class UStaticMeshComponent;
class UYanLoadoutComponent;

/** 在服务器推进特长槽位的占领进度；进度随 PlayerState 保留。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ALoadoutNodeActor : public AActor
{
	GENERATED_BODY()

public:
	ALoadoutNodeActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LoadoutNode")
	TObjectPtr<USphereComponent> TriggerVolume;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "LoadoutNode")
	TObjectPtr<UStaticMeshComponent> NodeVisual;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LoadoutNode", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float CaptureDuration = 6.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "LoadoutNode", meta = (ClampMin = "0.0", ForceUnits = "s"))
	float DecayDuration = 12.f;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	//~End AActor Interface

private:
	void AdvanceCapture(UYanLoadoutComponent& Loadout, bool bInside, bool bContested, float DeltaSeconds) const;
};

