#include "Hero/CharacterAnimationInstance.h"

#include "Camera/CameraStateComponent.h"
#include "GameFramework/Pawn.h"
#include "Math/RotationMatrix.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverAnimLibrary.h"
#include "Player/YanPlayerState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterAnimationInstance)

namespace
{
// 与 UAnimInstance 的旧方向算法一致：按角色轴判定角度大小和正负。
float CalculateSignedMovementAngle(const FVector& WorldVelocity, const FRotationMatrix& Axes)
{
	const FVector Direction = WorldVelocity.GetSafeNormal2D();
	if (Direction.IsNearlyZero())
	{
		return 0.f;
	}

	const double ForwardDot = FVector::DotProduct(Axes.GetScaledAxis(EAxis::X), Direction);
	const double RightDot = FVector::DotProduct(Axes.GetScaledAxis(EAxis::Y), Direction);
	const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(ForwardDot, -1.0, 1.0)));
	return static_cast<float>(RightDot < 0.0 ? -Angle : Angle);
}
}

void UCharacterAnimationInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	OwnerPawn = TryGetPawnOwner();
}

void UCharacterAnimationInstance::NativeUninitializeAnimation()
{
	OwnerPawn = nullptr;
	Super::NativeUninitializeAnimation();
}

void UCharacterAnimationInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	OwnerPawn = TryGetPawnOwner();
	if (!IsValid(OwnerPawn.Get()))
	{
		return;
	}

	const FMoverAnimData Data = UMoverAnimLibrary::GetAnimData(OwnerPawn->FindComponentByClass<UMoverComponent>());
	UpdateEssentialValues(DeltaSeconds, Data);
	UpdateStates(DeltaSeconds, Data);
}

bool UCharacterAnimationInstance::IsStarting() const
{
	return bHasMovementInput && GetMovementState() == EHeroMovementState::Moving
		&& GetMovementStateRecent() == EHeroMovementState::Idle && MovementStateHistory.TimeInState < 0.3f;
}

bool UCharacterAnimationInstance::IsPivoting() const
{
	if (Speed2D < PivotSpeedThreshold || !bHasAcceleration)
	{
		return false;
	}
	return FMath::Abs(FRotator3f::NormalizeAxis(AccelerationDirectionAngle - LocomotionDirectionAngle)) > PivotAngleThreshold;
}

bool UCharacterAnimationInstance::JustLanded() const
{
	return GetMovementMode() == EHeroMovementMode::Grounded
		&& MovementModeHistory.LastFrame == static_cast<int32>(EHeroMovementMode::InAir);
}

bool UCharacterAnimationInstance::JustStartedCrouch() const
{
	return GetStance() == EHeroStance::Crouch && StanceHistory.LastFrame == static_cast<int32>(EHeroStance::Stand);
}

bool UCharacterAnimationInstance::JustStoppedCrouch() const
{
	return GetStance() == EHeroStance::Stand && StanceHistory.LastFrame == static_cast<int32>(EHeroStance::Crouch);
}

bool UCharacterAnimationInstance::JustTeleported() const
{
	return FVector::Dist(CharacterLocation, CharacterLocationLastFrame) > TeleportDistanceThreshold;
}

void UCharacterAnimationInstance::UpdateEssentialValues(float DeltaSeconds, const FMoverAnimData& Data)
{
	VelocityLastFrame = Velocity;
	Velocity = Data.Velocity;
	Speed2D = Velocity.Size2D();
	bHasVelocity = IsMoving();
	if (bHasVelocity)
	{
		LastNonZeroVelocity = Velocity;
	}

	AccelerationLastFrame = Acceleration;
	FVector VelocityDelta = Velocity - VelocityLastFrame;
	VelocityDelta.Z = 0.0;
	Acceleration = DeltaSeconds > 0.f ? VelocityDelta / DeltaSeconds : FVector::ZeroVector;
	const float AccelSize = Acceleration.Size();
	bHasAcceleration = AccelSize > 1.f;
	AccelerationAmount = MaxAnimAcceleration > 0.f ? FMath::Clamp(AccelSize / MaxAnimAcceleration, 0.f, 1.f) : 0.f;

	bHasMovementInput = Data.bHasMovementInput;
	bIsInAir = Data.bIsInAir;
	bIsCrouching = Data.bIsCrouching;
	const UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(OwnerPawn.Get());
	bIsFirstPerson = CameraState && CameraState->GetEffectivePerspective() == ECameraPerspective::FirstPerson;

	CharacterLocationLastFrame = CharacterLocation;
	CharacterLocation = OwnerPawn->GetActorLocation();
	GroundDistance = Data.GroundDistance;

	const FRotationMatrix Axes(OwnerPawn->GetActorRotation());
	LocomotionDirectionAngle = CalculateSignedMovementAngle(Velocity, Axes);
	AccelerationDirectionAngle = CalculateSignedMovementAngle(Acceleration, Axes);

	FRotator ViewRotation = OwnerPawn->GetControlRotation();
	if (!OwnerPawn->IsLocallyControlled())
	{
		if (const AYanPlayerState* YanPlayerState = OwnerPawn->GetPlayerState<AYanPlayerState>())
		{
			ViewRotation = YanPlayerState->GetReplicatedViewRotation();
		}
	}
	AimPitch = FRotator::NormalizeAxis(ViewRotation.Pitch);
}

void UCharacterAnimationInstance::UpdateStates(float DeltaSeconds, const FMoverAnimData& Data)
{
	const EHeroMovementMode Mode = bIsInAir ? EHeroMovementMode::InAir : EHeroMovementMode::Grounded;
	MovementModeHistory.Update(static_cast<int32>(Mode), DeltaSeconds, MovementModeRecentWindow);
	bIsJumping = bIsInAir && Velocity.Z > JumpVerticalSpeedThreshold;
	bIsFalling = bIsInAir && !bIsJumping;
	if (JustLanded())
	{
		LandVelocity = VelocityLastFrame.Z;
	}

	const EHeroRotationMode Rotation = bIsFirstPerson ? EHeroRotationMode::Strafe : EHeroRotationMode::OrientToMovement;
	RotationModeHistory.Update(static_cast<int32>(Rotation), DeltaSeconds, RecentStateWindow);
	const EHeroMovementState State = bHasVelocity && bHasMovementInput ? EHeroMovementState::Moving : EHeroMovementState::Idle;
	MovementStateHistory.Update(static_cast<int32>(State), DeltaSeconds, RecentStateWindow);

	EHeroGait Gait = EHeroGait::Walk;
	if (Data.bIsSprinting && Speed2D >= GaitRunSpeedThreshold)
	{
		Gait = EHeroGait::Sprint;
	}
	else if (Speed2D >= GaitWalkSpeedThreshold)
	{
		Gait = EHeroGait::Run;
	}
	GaitHistory.Update(static_cast<int32>(Gait), DeltaSeconds, RecentStateWindow);

	const EHeroStance Stance = bIsCrouching ? EHeroStance::Crouch : EHeroStance::Stand;
	StanceHistory.Update(static_cast<int32>(Stance), DeltaSeconds, RecentStateWindow);

	EHeroMovementDirection Direction = GetMovementDirection();
	if (bHasVelocity)
	{
		const float AbsAngle = FMath::Abs(LocomotionDirectionAngle);
		if (AbsAngle <= 60.f)
		{
			Direction = EHeroMovementDirection::Forward;
		}
		else if (AbsAngle >= 120.f)
		{
			Direction = EHeroMovementDirection::Backward;
		}
		else
		{
			Direction = LocomotionDirectionAngle > 0.f ? EHeroMovementDirection::Right : EHeroMovementDirection::Left;
		}
	}
	MovementDirectionHistory.Update(static_cast<int32>(Direction), DeltaSeconds, RecentStateWindow);
	bShouldMove = State == EHeroMovementState::Moving && Mode == EHeroMovementMode::Grounded;
}
