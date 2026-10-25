#pragma once

#include "Actor/MoverAttractionActor.h"
#include "AttractorGojoBlue.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UOrbChargeComponent;
class UStaticMeshComponent;
class USoundBase;

/** 苍：蓄力期间吸引周围 Pawn，松手后由施法者视角操控。 */
UCLASS(MinimalAPI)
class AAttractorGojoBlue : public AMoverAttractionActor
{
	GENERATED_BODY()

public:
	UE_API AAttractorGojoBlue();

protected:
	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	//~End AActor Interface

	//~Begin AMoverAttractionActor Interface
	UE_API virtual float GetAttractRadius_Implementation() const override;
	//~End AMoverAttractionActor Interface

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ShinjukuShowdown|Blue")
	TObjectPtr<UStaticMeshComponent> MeshComp;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Yan|ShinjukuShowdown|Blue")
	TObjectPtr<UOrbChargeComponent> ChargeComponent;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|ShinjukuShowdown|Blue")
	FVector2D AttractRadiusRange = FVector2D(100.0f, 500.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan|ShinjukuShowdown|Blue")
	FVector2D ScaleRange = FVector2D(0.25f, 1.0f);

	UPROPERTY(EditDefaultsOnly, Category = "Yan|ShinjukuShowdown|Blue")
	TArray<TObjectPtr<USoundBase>> TierSounds;
};

#undef UE_API
