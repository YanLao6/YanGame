#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DomainEntryPoint.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 领域专用落点，不参与 GameMode 的 PlayerStart 选择。 */
UCLASS(MinimalAPI, Blueprintable)
class ADomainEntryPoint : public AActor
{
	GENERATED_BODY()

public:
	UE_API ADomainEntryPoint();

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	int32 ParticipantIndex = 0;
};

#undef UE_API
