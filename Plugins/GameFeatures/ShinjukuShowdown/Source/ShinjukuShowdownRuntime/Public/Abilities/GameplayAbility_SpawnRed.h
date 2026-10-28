#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "GameplayAbility_SpawnRed.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APushGojoRed;

/** 使用 Mover 上传的玩家视线，在服务器发射赫。 */
UCLASS(MinimalAPI)
class UGameplayAbility_SpawnRed : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_SpawnRed(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	//~End UGameplayAbility Interface

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Red")
	TSubclassOf<APushGojoRed> RedActorClass;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Red")
	float SpawnForwardOffset = 100.0f;
};

#undef UE_API
