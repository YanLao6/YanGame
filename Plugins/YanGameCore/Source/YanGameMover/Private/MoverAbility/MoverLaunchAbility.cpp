#include "MoverAbility/MoverLaunchAbility.h"

#include "AbilitySystemComponent.h"
#include "Actor/YanHookProjectile.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverLibrary/MoverGameplayLibrary.h"
#include "MoverLibrary/MoverMovementLibrary.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverLaunchAbility)

UMoverLaunchAbility::UMoverLaunchAbility(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
	// 本地预测投射物表现，服务端碰撞决定击飞。
	bServerRespectsRemoteAbilityCancellation = false;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
}

void UMoverLaunchAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	APawn* OwnerPawn = Cast<APawn>(GetAvatarActorFromActorInfo());
	UMoverComponent* MoverComp = OwnerPawn ? OwnerPawn->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!ActorInfo || !MoverComp || !ProjectileClass || !FMath::IsFinite(ProjectileSpeed) || ProjectileSpeed <= 0.f
	    || !CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	const auto* CharInputs = MoverComp->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector AimLocation = OwnerPawn->GetPawnViewLocation();
	const FRotator AimRotation = CharInputs ? CharInputs->ControlRotation : OwnerPawn->GetActorRotation();
	AYanHookProjectile* Projectile = UMoverGameplayLibrary::SpawnHookProjectile(MoverComp, ProjectileClass, AimLocation, AimRotation);
	if (!IsValid(Projectile) || !FMath::IsFinite(Projectile->MaxTravelDistance) || Projectile->MaxTravelDistance <= 0.f)
	{
		if (IsValid(Projectile))
		{
			Projectile->Destroy();
		}
		EndAbility(Handle, ActorInfo, ActivationInfo, ActorInfo->IsNetAuthority(), true);
		return;
	}

	PendingProjectile = Projectile;
	Projectile->SetReplicates(false);
	Projectile->OnHookHit.AddDynamic(this, &UMoverLaunchAbility::HandleProjectileHit);
	Projectile->OnHookMissed.AddDynamic(this, &UMoverLaunchAbility::HandleProjectileMissed);
	const float FlightSeconds = Projectile->MaxTravelDistance / ProjectileSpeed;
	OwnerPawn->GetWorldTimerManager().SetTimer(FlightTimer, this, &UMoverLaunchAbility::OnFlightExpired,
		FMath::Max(FlightSeconds, UE_KINDA_SMALL_NUMBER), false);
	Projectile->Launch(AimRotation.Vector(), ProjectileSpeed);
}

void UMoverLaunchAbility::HandleProjectileHit(AYanHookProjectile* Projectile, const FHitResult& Hit)
{
	if (Projectile != PendingProjectile)
	{
		return;
	}

	const auto* ActorInfo = GetCurrentActorInfo();
	if (ActorInfo && ActorInfo->IsNetAuthority() && Hit.IsValidBlockingHit())
	{
		APawn* Target = Cast<APawn>(Hit.GetActor());
		if (UMoverComponent* Mover = Target ? Target->FindComponentByClass<UMoverComponent>() : nullptr)
		{
			const FVector Direction = (Projectile->GetActorForwardVector()
				+ FVector::UpVector * FMath::Clamp(UpwardRatio, 0.f, 1.f)).GetSafeNormal();
			UMoverMovementLibrary::QueueLaunchMove(Mover, Direction * LaunchSpeed, FName("Falling"), LaunchDurationMs);
		}
	}
	OnFlightExpired();
}

void UMoverLaunchAbility::HandleProjectileMissed(AYanHookProjectile* Projectile)
{
	if (Projectile == PendingProjectile)
	{
		OnFlightExpired();
	}
}

void UMoverLaunchAbility::OnFlightExpired()
{
	const auto* ActorInfo = GetCurrentActorInfo();
	EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, GetCurrentActivationInfo(), ActorInfo && ActorInfo->IsNetAuthority(), false);
}

void UMoverLaunchAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlightTimer);
	}
	AYanHookProjectile* Projectile = PendingProjectile;
	PendingProjectile = nullptr;
	if (IsValid(Projectile))
	{
		Projectile->OnHookHit.RemoveDynamic(this, &UMoverLaunchAbility::HandleProjectileHit);
		Projectile->OnHookMissed.RemoveDynamic(this, &UMoverLaunchAbility::HandleProjectileMissed);
		Projectile->Destroy();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
