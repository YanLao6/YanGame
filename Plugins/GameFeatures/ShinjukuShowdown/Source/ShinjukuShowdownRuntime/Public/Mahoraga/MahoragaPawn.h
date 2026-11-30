#pragma once

#include "Mahoraga/Mahoraga.h"
#include "MahoragaPawn.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 魔虚罗的服务器自主策略，向已有 Mover 输入生产者提交移动意图。 */
UCLASS(MinimalAPI, Blueprintable)
class AMahoragaPawn : public AMahoraga
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Mahoraga")
	float SearchRadius = 2500.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Mahoraga")
	float AttackDistance = 180.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Mahoraga")
	float FollowDistance = 350.0f;

protected:
	//~Begin AMahoraga Interface
	UE_API virtual void UpdateAutonomy_Implementation(float DeltaSeconds) override;
	//~End AMahoraga Interface

private:
	TWeakObjectPtr<APawn> CombatTarget;
	FVector Waypoint = FVector::ZeroVector;
	float SearchRemaining = 0.0f;
	float AttackRemaining = 0.0f;
};

#undef UE_API
