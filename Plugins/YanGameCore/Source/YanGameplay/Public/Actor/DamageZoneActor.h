#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "DamageZoneActor.generated.h"


class UBoxComponent;
class UGameplayEffect;
class UPrimitiveComponent;

/** 向进入触发区且拥有 ASC 的对象施加配置的 GameplayEffect。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ADamageZoneActor : public AActor
{
	GENERATED_BODY()

public:
	ADamageZoneActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DamageZone")
	TObjectPtr<UBoxComponent> TriggerBox;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DamageZone")
	TSubclassOf<UGameplayEffect> DamageEffect;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DamageZone")
	float EffectLevel = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DamageZone")
	FGameplayTag DamageSetByCallerTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DamageZone")
	float DamageMagnitude = 10.f;

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& Hit);
};

