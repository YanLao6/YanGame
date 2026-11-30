#pragma once

#include "CoreMinimal.h"
#include "HeroAnimTypes.generated.h"


UENUM(BlueprintType)
enum class EHeroMovementMode : uint8
{
	Grounded,
	InAir
};

UENUM(BlueprintType)
enum class EHeroRotationMode : uint8
{
	OrientToMovement,
	Strafe
};

UENUM(BlueprintType)
enum class EHeroMovementState : uint8
{
	Idle,
	Moving
};

UENUM(BlueprintType)
enum class EHeroGait : uint8
{
	Walk,
	Run,
	Sprint
};

UENUM(BlueprintType)
enum class EHeroStance : uint8
{
	Stand,
	Crouch
};

UENUM(BlueprintType)
enum class EHeroMovementDirection : uint8
{
	Forward,
	Backward,
	Left,
	Right
};

/** 记录一条动画状态轴的当前值、上一帧以及最近一次切换。 */
USTRUCT(BlueprintType)
struct YANGAMEPLAY_API FHeroStateHistory
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "State")
	int32 Current = 0;

	UPROPERTY(BlueprintReadOnly, Category = "State")
	int32 LastFrame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "State")
	int32 Recent = 0;

	UPROPERTY(BlueprintReadOnly, Category = "State")
	float TimeInState = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "State")
	float LastStateDuration = 0.f;

	/** 推进一帧历史；超过窗口后 Recent 收敛到 Current。 */
	void Update(int32 NewValue, float DeltaSeconds, float RecentThreshold)
	{
		LastFrame = Current;
		if (NewValue != Current)
		{
			Recent = Current;
			LastStateDuration = TimeInState;
			Current = NewValue;
			TimeInState = 0.f;
			return;
		}

		TimeInState += DeltaSeconds;
		if (TimeInState > RecentThreshold)
		{
			Recent = Current;
		}
	}
};

