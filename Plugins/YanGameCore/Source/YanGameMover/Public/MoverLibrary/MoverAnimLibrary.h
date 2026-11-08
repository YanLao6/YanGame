#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "MoverAnimLibrary.generated.h"

#define UE_API YANGAMEMOVER_API

class UMoverComponent;

/** 游戏线程采样的 Mover 动画数据，供动画更新读取。 */
USTRUCT(BlueprintType)
struct UE_API FMoverAnimData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FVector Velocity = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly)
	FVector MovementIntent = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly)
	float GravityZ = -980.f;

	UPROPERTY(BlueprintReadOnly)
	float GroundDistance = 0.f;

	UPROPERTY(BlueprintReadOnly)
	bool bIsInAir = false;

	UPROPERTY(BlueprintReadOnly)
	bool bIsCrouching = false;

	UPROPERTY(BlueprintReadOnly)
	bool bIsSliding = false;

	UPROPERTY(BlueprintReadOnly)
	bool bIsSprinting = false;

	UPROPERTY(BlueprintReadOnly)
	bool bHasMovementInput = false;
};

/** 动画数据采样，不依赖具体 Pawn 类型，也不改变运动状态。 */
UCLASS(MinimalAPI)
class UMoverAnimLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 在游戏线程读取 Mover 状态并采样地面距离；Mover 为空时返回默认值。 */
	UFUNCTION(BlueprintPure, Category = "Mover|Animation")
	static UE_API FMoverAnimData GetAnimData(const UMoverComponent* Mover);
};

#undef UE_API
