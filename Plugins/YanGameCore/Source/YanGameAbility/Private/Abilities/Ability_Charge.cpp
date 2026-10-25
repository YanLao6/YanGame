#include "Abilities/Ability_Charge.h"

#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "Abilities/Tasks/AbilityTask_WaitInputRelease.h"
#include "Components/OrbChargeComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Ability_Charge)

namespace OrbCharge
{
	constexpr float OrbUpdateInterval = 0.1f;
}

UAbility_Charge::UAbility_Charge(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
}

void UAbility_Charge::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	if (!IsActive())
	{
		return;
	}

	PlayMontage(ChargeMontage, /*bStopWhenAbilityEnds=*/true);
	ChargeStartTime = GetWorld()->GetTimeSeconds();

	APawn* Caster = Cast<APawn>(ActorInfo->AvatarActor.Get());
	if (HasAuthority(&ActivationInfo))
	{
		if (!Caster || !OrbClass)
		{
			EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
			return;
		}

		FActorSpawnParameters SpawnParams;
		// Owner 设为施法者，蓄力球才能沿施法者的连接发 Server RPC
		SpawnParams.Owner = Caster;
		SpawnParams.Instigator = Caster;
		Orb = GetWorld()->SpawnActor<AActor>(OrbClass, Caster->GetActorTransform(), SpawnParams);
		if (!Orb || !Orb->FindComponentByClass<UOrbChargeComponent>())
		{
			EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
			return;
		}

		if (USkeletalMeshComponent* Mesh = Caster->FindComponentByClass<USkeletalMeshComponent>())
		{
			Orb->AttachToComponent(Mesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, OrbSocket);
		}

		UpdateOrbCharge();
		GetWorld()->GetTimerManager().SetTimer(ChargeTimer, this, &ThisClass::UpdateOrbCharge, OrbCharge::OrbUpdateInterval, /*bLoop=*/true);
	}

	UAbilityTask_WaitInputRelease* WaitRelease = UAbilityTask_WaitInputRelease::WaitInputRelease(this, /*bTestAlreadyReleased=*/true);
	WaitRelease->OnRelease.AddDynamic(this, &ThisClass::HandleInputReleased);
	WaitRelease->ReadyForActivation();
}

void UAbility_Charge::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo))
	{
		GetWorld()->GetTimerManager().ClearTimer(ChargeTimer);

		// 发射后蓄力球已交出，这里只清理未发射的
		if (Orb)
		{
			AActor* HeldOrb = Orb;
			Orb = nullptr;
			HeldOrb->Destroy();
		}
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UAbility_Charge::HandleInputReleased(float TimeHeld)
{
	GetWorld()->GetTimerManager().ClearTimer(ChargeTimer);
	if (!IsActive())
	{
		return;
	}
	if (HasAuthority(&CurrentActivationInfo))
	{
		UpdateOrbCharge();
	}

	// 松手动画通常会跨过技能结束，需播完
	PlayMontage(ReleaseMontage, /*bStopWhenAbilityEnds=*/false);
	OnChargeReleased(FMath::Clamp(TimeHeld, 0.0f, MaxChargeTime));
}

void UAbility_Charge::OnChargeReleased(float ChargeSeconds)
{
	EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
}

float UAbility_Charge::GetChargeAlpha(float ChargeSeconds) const
{
	return FMath::Clamp(ChargeSeconds / FMath::Max(MaxChargeTime, UE_KINDA_SMALL_NUMBER), 0.0f, 1.0f);
}

int32 UAbility_Charge::GetChargeTier(float ChargeSeconds) const
{
	return FMath::Clamp(FMath::FloorToInt32(GetChargeAlpha(ChargeSeconds) * (ChargeTierCount - 1)), 0, ChargeTierCount - 1);
}

float UAbility_Charge::GetHeldSeconds() const
{
	return FMath::Clamp(static_cast<float>(GetWorld()->GetTimeSeconds() - ChargeStartTime), 0.0f, MaxChargeTime);
}

void UAbility_Charge::UpdateOrbCharge()
{
	if (Orb)
	{
		const float ChargeSeconds = GetHeldSeconds();
		if (UOrbChargeComponent* Charge = Orb->FindComponentByClass<UOrbChargeComponent>())
		{
			Charge->AuthSetCharge(GetChargeAlpha(ChargeSeconds), GetChargeTier(ChargeSeconds));
		}
	}
}

void UAbility_Charge::PlayMontage(UAnimMontage* Montage, bool bStopWhenAbilityEnds)
{
	if (!Montage)
	{
		return;
	}

	UAbilityTask_PlayMontageAndWait* MontageTask = UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(this, NAME_None, Montage, 1.0f, NAME_None, bStopWhenAbilityEnds);
	MontageTask->ReadyForActivation();
}
