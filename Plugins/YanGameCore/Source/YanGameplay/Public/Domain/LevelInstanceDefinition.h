#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LevelInstanceDefinition.generated.h"

#define UE_API YANGAMEPLAY_API

/** 角色领域的外部场景和可选内部场景，不负责玩法生命周期。 */
UCLASS(BlueprintType)
class ULevelInstanceDefinition : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    TSoftObjectPtr<UWorld> ExteriorLevel;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    TSoftObjectPtr<UWorld> InteriorLevel;
};

#undef UE_API
