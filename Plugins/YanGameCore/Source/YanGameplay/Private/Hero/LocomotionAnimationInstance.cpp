#include "Hero/LocomotionAnimationInstance.h"

#include "AbilitySystemComponent.h"
#include "GameFramework/Pawn.h"
#include "Messages/VerbMessageHelpers.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverAnimLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LocomotionAnimationInstance)

void ULocomotionAnimationInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	OwnerPawn = TryGetPawnOwner();
}

void ULocomotionAnimationInstance::NativeUninitializeAnimation()
{
	BoundTagPropertyMap.Reset();
	BoundASC.Reset();
	OwnerPawn.Reset();
	Super::NativeUninitializeAnimation();
}

void ULocomotionAnimationInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	APawn* Pawn = OwnerPawn.Get();
	if (!Pawn)
	{
		Pawn = TryGetPawnOwner();
		OwnerPawn = Pawn;
		if (!IsValid(Pawn))
		{
			UpdateTagPropertyMap(nullptr);
			return;
		}
	}

	UpdateTagPropertyMap(UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Pawn));
	const FMoverAnimData Data = UMoverAnimLibrary::GetAnimData(Pawn->FindComponentByClass<UMoverComponent>());
	GroundDistance = Data.GroundDistance;
	bMoverIsOnGround = !Data.bIsInAir;
	bMoverIsCrouching = Data.bIsCrouching;
	bMoverIsSliding = Data.bIsSliding;
	MoverGravityZ = Data.GravityZ;
	MoverLastUpdateVelocity = Data.Velocity;
	MoverAcceleration = Data.MovementIntent;
	MoverAcceleration.Z = 0.0;
}

void ULocomotionAnimationInstance::UpdateTagPropertyMap(UAbilitySystemComponent* ASC)
{
	if (BoundTagPropertyMap.IsSet() && ASC && BoundASC.Get() == ASC)
	{
		return;
	}

	BoundTagPropertyMap.Reset();
	BoundASC = ASC;
	if (ASC)
	{
		BoundTagPropertyMap.Emplace(GameplayTagPropertyMap);
		BoundTagPropertyMap->Initialize(this, ASC);
	}
}
