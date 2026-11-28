#include "Grapple/YanGrappleAuthorityComponent.h"

#include "Actor/YanHookProjectile.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverDataModelTypes.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "MoverMode/Grappling/ChaosGrapplingExitCheck.h"
#include "Security/YanMoverAbilityAuth.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanGrappleAuthorityComponent)

UYanGrappleAuthorityComponent::UYanGrappleAuthorityComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

UYanGrappleAuthorityComponent* UYanGrappleAuthorityComponent::TrackServerProjectile(AYanHookProjectile* Projectile, const float MaxHookedSeconds, const float InSelfPullDelaySeconds)
{
	AActor* Owner = IsValid(Projectile) ? Projectile->GetOwner() : nullptr;
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	auto* Security = World ? World->GetSubsystem<UYanMoverSecuritySubsystem>() : nullptr;
	if (!Security || !Owner->HasAuthority() || !Projectile->HasAuthority())
	{
		return nullptr;
	}

	auto* Mover = Owner->FindComponentByClass<UCharacterMoverComponent>();
	TSharedPtr<FYanMoverAbilityAuth> Auth = Security->FindOrCreateAuth(Owner);
	if (!Mover || !Auth)
	{
		return nullptr;
	}

	auto* Component = Owner->FindComponentByClass<UYanGrappleAuthorityComponent>();
	if (!Component)
	{
		Component = NewObject<UYanGrappleAuthorityComponent>(Owner);
		Component->RegisterComponent();
	}
	Component->ResetSession();
	Component->AbilityAuth = MoveTemp(Auth);
	Component->TrackedProjectile = Projectile;
	Component->OwnerMover = Mover;
	Component->HookedDurationSeconds = FMath::Max(MaxHookedSeconds, 0.0f);
	Component->SelfPullDelaySeconds = FMath::Max(InSelfPullDelaySeconds, 0.0f);
	Projectile->OnHookHit.AddDynamic(Component, &UYanGrappleAuthorityComponent::ConfirmFirstHit);
	Component->SetComponentTickEnabled(true);
	return Component;
}

void UYanGrappleAuthorityComponent::StopTrackingProjectile(AYanHookProjectile* Projectile)
{
	if (Projectile && TrackedProjectile == TWeakObjectPtr<AYanHookProjectile>(Projectile))
	{
		ResetSession();
	}
}

void UYanGrappleAuthorityComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ResetSession();
	Super::EndPlay(EndPlayReason);
}

void UYanGrappleAuthorityComponent::ResetSession()
{
	if (AYanHookProjectile* Projectile = TrackedProjectile.Get())
	{
		Projectile->OnHookHit.RemoveDynamic(this, &UYanGrappleAuthorityComponent::ConfirmFirstHit);
	}
	if (AbilityAuth)
	{
		AbilityAuth->SetServerGrappleInput({});
		AbilityAuth.Reset();
	}
	TrackedProjectile.Reset();
	OwnerMover.Reset();
	TargetMover.Reset();
	bHitResolved = false;
	bHitAccepted = false;
	bHitMoverPawn = false;
	SetComponentTickEnabled(false);
}

void UYanGrappleAuthorityComponent::ConfirmFirstHit(AYanHookProjectile* Projectile, const FHitResult& Hit)
{
	if (Projectile != TrackedProjectile.Get() || bHitResolved)
	{
		return;
	}
	bHitResolved = true;

	AActor* Owner = GetOwner();
	if (!Hit.IsValidBlockingHit() || Hit.GetActor() == Owner || !YanMoverSecurity::IsFiniteVector(Hit.ImpactPoint)
		|| FVector::DistSquared(Owner->GetActorLocation(), Hit.ImpactPoint) > FMath::Square(static_cast<double>(MaxHookRange)))
	{
		return;
	}

	SurfaceAnchor = Hit.ImpactPoint;
	if (const APawn* Pawn = Cast<APawn>(Hit.GetActor()))
	{
		TargetMover = Pawn->FindComponentByClass<UCharacterMoverComponent>();
	}
	bHitMoverPawn = TargetMover.IsValid();
	bHitAccepted = true;
	HookedAtSeconds = GetWorld()->GetTimeSeconds();
	SelfPullAtSeconds = -1.0;
	NextRefreshAtSeconds = HookedAtSeconds;
}

void UYanGrappleAuthorityComponent::TickComponent(const float DeltaTime, const ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	static const FGameplayTag GrappleTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Grapple"));
	if (!TrackedProjectile.IsValid() || !OwnerMover.IsValid() || !AbilityAuth || !AbilityAuth->IsWindowAuthorized(GrappleTag))
	{
		ResetSession();
		return;
	}
	if (!bHitAccepted)
	{
		return;
	}

	const double Now = GetWorld()->GetTimeSeconds();
	const double Expiry = HookedAtSeconds + HookedDurationSeconds;
	if (Now >= Expiry)
	{
		ResetSession();
		return;
	}

	FVector HookLocation = SurfaceAnchor;
	FVector MeetPoint = SurfaceAnchor;
	bool bPullSelf = true;
	bool bPullTarget = false;
	if (bHitMoverPawn)
	{
		UCharacterMoverComponent* Target = TargetMover.Get();
		const AActor* TargetActor = Target ? Target->GetOwner() : nullptr;
		if (!IsValid(TargetActor))
		{
			ResetSession();
			return;
		}

		const FVector OwnerLocation = GetOwner()->GetActorLocation();
		HookLocation = TargetActor->GetActorLocation();
		if (FVector::DistSquared(OwnerLocation, HookLocation) > FMath::Square(static_cast<double>(MaxHookRange) * 1.25))
		{
			ResetSession();
			return;
		}

		// 整次命中共用截止时间。离地状态变化只改变谁被拉动。
		const double TargetExpiry = FMath::Min(Expiry, HookedAtSeconds + MaxPullDurationSeconds);
		const bool bSelfOnGround = OwnerMover->IsOnGround();
		const bool bTargetOnGround = Target->IsOnGround();
		bPullSelf = !bSelfOnGround || bTargetOnGround;
		bPullTarget = Now < TargetExpiry && (!bTargetOnGround || bSelfOnGround);
		MeetPoint = bPullSelf && bPullTarget ? (OwnerLocation + HookLocation) * 0.5 : (bPullSelf ? HookLocation : OwnerLocation);
	}

	const auto* CharacterInputs = OwnerMover->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const auto* OwnerState = OwnerMover->GetSyncState().SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!CharacterInputs || !OwnerState || UChaosGrapplingExitCheck::IsHookOutsideForwardHemisphere(
		OwnerState->GetLocation_WorldSpace(), HookLocation, CharacterInputs->ControlRotation.Yaw))
	{
		ResetSession();
		return;
	}

	if (bPullTarget && Now >= NextRefreshAtSeconds)
	{
		const double TargetExpiry = FMath::Min(Expiry, HookedAtSeconds + MaxPullDurationSeconds);
		NextRefreshAtSeconds = Now + RefreshIntervalSeconds;
		UMoverAuthorityLibrary::ApplyGrapplePull(TargetMover.Get(), MeetPoint, PullAcceleration, MaxPullSpeed, StopDistance,
			RefreshIntervalSeconds * 2000.0f, static_cast<float>(TargetExpiry - Now));
	}

	if (SelfPullAtSeconds < 0.0)
	{
		SelfPullAtSeconds = Now + (bPullTarget ? SelfPullDelaySeconds : 0.0f);
	}
	AbilityAuth->SetServerGrappleInput({HookLocation, MeetPoint, bPullSelf && Now >= SelfPullAtSeconds});
}
