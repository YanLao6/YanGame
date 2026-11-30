#pragma once

#include "Animation/AnimInstance.h"
#include "Hero/HeroAnimTypes.h"
#include "CharacterAnimationInstance.generated.h"


struct FMoverAnimData;

/** 在游戏线程采样角色运动并维护 AnimGraph 所需的状态历史。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API UCharacterAnimationInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float MovingSpeedThreshold = 3.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float GaitWalkSpeedThreshold = 710.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float GaitRunSpeedThreshold = 550.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float MaxAnimAcceleration = 2048.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float HeavyLandSpeedThreshold = 700.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float TeleportDistanceThreshold = 200.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float PivotSpeedThreshold = 100.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float PivotAngleThreshold = 45.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float JumpVerticalSpeedThreshold = 10.f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float RecentStateWindow = 0.1f;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Anim|Config")
	float MovementModeRecentWindow = 0.2f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim")
	TObjectPtr<APawn> OwnerPawn;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	FVector Velocity = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	FVector VelocityLastFrame = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	float Speed2D = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	bool bHasVelocity = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	FVector LastNonZeroVelocity = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	FVector Acceleration = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	FVector AccelerationLastFrame = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	float AccelerationAmount = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	bool bHasAcceleration = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	float LocomotionDirectionAngle = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	float AccelerationDirectionAngle = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	float AimPitch = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	FVector CharacterLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|Essential")
	float GroundDistance = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bHasMovementInput = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bIsInAir = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bIsCrouching = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bIsFirstPerson = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bShouldMove = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bIsJumping = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	bool bIsFalling = false;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	float LandVelocity = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	FHeroStateHistory MovementModeHistory;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	FHeroStateHistory RotationModeHistory;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	FHeroStateHistory MovementStateHistory;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	FHeroStateHistory GaitHistory;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	FHeroStateHistory StanceHistory;

	UPROPERTY(BlueprintReadOnly, Category = "Yan|Anim|State")
	FHeroStateHistory MovementDirectionHistory;

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroMovementMode GetMovementMode() const { return static_cast<EHeroMovementMode>(MovementModeHistory.Current); }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroRotationMode GetRotationMode() const { return static_cast<EHeroRotationMode>(RotationModeHistory.Current); }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroMovementState GetMovementState() const { return static_cast<EHeroMovementState>(MovementStateHistory.Current); }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroMovementState GetMovementStateRecent() const { return static_cast<EHeroMovementState>(MovementStateHistory.Recent); }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroGait GetGait() const { return static_cast<EHeroGait>(GaitHistory.Current); }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroStance GetStance() const { return static_cast<EHeroStance>(StanceHistory.Current); }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|State")
	EHeroMovementDirection GetMovementDirection() const { return static_cast<EHeroMovementDirection>(MovementDirectionHistory.Current); }

	/** 当前速度是否高于静止阈值。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool IsMoving() const { return Speed2D > MovingSpeedThreshold; }

	/** 有输入且刚从 Idle 切换到 Moving。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool IsStarting() const;

	/** 水平加速度方向明显偏离移动方向。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool IsPivoting() const;

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool JustLanded() const;

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool JustLandedHeavy() const { return JustLanded() && FMath::Abs(LandVelocity) > HeavyLandSpeedThreshold; }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool ShouldStop() const { return !bIsInAir && !bHasMovementInput; }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	float GetTimeInAir() const { return bIsInAir ? MovementModeHistory.TimeInState : 0.f; }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	float GetTimeInStance() const { return StanceHistory.TimeInState; }

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool JustStartedCrouch() const;

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool JustStoppedCrouch() const;

	UFUNCTION(BlueprintPure, Category = "Yan|Anim|Query")
	bool JustTeleported() const;

protected:
	//~Begin UAnimInstance Interface
	virtual void NativeInitializeAnimation() override;
	virtual void NativeUninitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	//~End UAnimInstance Interface

private:
	void UpdateEssentialValues(float DeltaSeconds, const FMoverAnimData& Data);
	void UpdateStates(float DeltaSeconds, const FMoverAnimData& Data);

	FVector CharacterLocationLastFrame = FVector::ZeroVector;
};

