#include "MoverLibrary/MoverAnimLibrary.h"

#include "Components/CapsuleComponent.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MoverComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverAnimLibrary)

FMoverAnimData UMoverAnimLibrary::GetAnimData(const UMoverComponent* Mover)
{
	check(IsInGameThread());
	FMoverAnimData Data;
	if (!Mover)
	{
		return Data;
	}

	Data.Velocity = Mover->GetVelocity();
	Data.MovementIntent = Mover->GetMovementIntent();
	Data.GravityZ = Mover->GetGravityAcceleration().Z;
	Data.bHasMovementInput = Data.MovementIntent.SizeSquared() > 0.01f;
	static const FName SlidingMode(TEXT("Sliding"));
	Data.bIsSliding = Mover->GetMovementModeName() == SlidingMode;
	static const FGameplayTag SprintingTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.IsSprinting"));
	Data.bIsSprinting = Mover->HasGameplayTag(SprintingTag, true);
	if (const UCharacterMoverComponent* CharacterMover = Cast<UCharacterMoverComponent>(Mover))
	{
		Data.bIsInAir = CharacterMover->IsAirborne();
		Data.bIsCrouching = CharacterMover->IsCrouching();
	}
	if (!Data.bIsInAir)
	{
		return Data;
	}

	// 腾空时探测远处地面，供动画预判落地；贴地时无需额外查询。
	constexpr float MaxTraceDistance = 2000.f;
	Data.GroundDistance = MaxTraceDistance;
	const AActor* Owner = Mover->GetOwner();
	const UWorld* World = Mover->GetWorld();
	const UCapsuleComponent* Capsule = Owner ? Owner->FindComponentByClass<UCapsuleComponent>() : nullptr;
	if (Owner && World && Capsule)
	{
		const float CapsuleHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
		const FVector Start = Owner->GetActorLocation();
		const FVector End = Start - FVector(0.f, 0.f, MaxTraceDistance + CapsuleHalfHeight);
		FHitResult Hit;
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(MoverAnimGroundDistance), false, Owner);
		World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
		if (Hit.bBlockingHit)
		{
			Data.GroundDistance = FMath::Max(Hit.Distance - CapsuleHalfHeight, 0.f);
		}
	}
	return Data;
}
