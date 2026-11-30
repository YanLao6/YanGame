#pragma once

#include "GameFramework/Actor.h"
#include "OutOfBoundsVolume.generated.h"

class UBoxComponent;
class UPrimitiveComponent;

/** 当玩家在服务器上进入判定体积时，向能力系统发送出界事件。 */
UCLASS(Blueprintable)
class AOutOfBoundsVolume : public AActor
{
	GENERATED_BODY()

public:
	AOutOfBoundsVolume();

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Collision", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UBoxComponent> TriggerBox;

	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
};
