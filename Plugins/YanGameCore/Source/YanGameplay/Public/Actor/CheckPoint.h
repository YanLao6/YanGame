#pragma once

#include "Player/ModularPlayerStart.h"
#include "CheckPoint.generated.h"


class UBoxComponent;
class UPrimitiveComponent;

/** 可由子类补充逻辑的检查点出生位置。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ACheckPoint : public AModularPlayerStart
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "Checkpoint")
	TObjectPtr<UBoxComponent> Box;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void OnBoxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	TWeakObjectPtr<UBoxComponent> BoundBox;
};

