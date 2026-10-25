#include "Abilities/Ability_AttractOrb.h"

#include "Actor/MoverAttractionActor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Ability_AttractOrb)

void UAbility_AttractOrb::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || !HasAuthority(&ActivationInfo))
	{
		return;
	}

	// 已松手时 WaitInputRelease 可在父类激活期间同步进入操控阶段。
	AMoverAttractionActor* Attractor = Orb ? Cast<AMoverAttractionActor>(Orb) : LaunchedOrb.Get();
	if (!IsValid(Attractor))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}
	Attractor->OnDestroyed.AddUniqueDynamic(this, &ThisClass::HandleOrbDestroyed);
}

void UAbility_AttractOrb::OnChargeReleased(float ChargeSeconds)
{
	if (!HasAuthority(&CurrentActivationInfo))
	{
		return;
	}

	AMoverAttractionActor* Attractor = Cast<AMoverAttractionActor>(Orb);
	if (!IsValid(Attractor))
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, true);
		return;
	}

	Orb = nullptr;
	LaunchedOrb = Attractor;
	Attractor->StartControl();
	Attractor->SetLifeSpan(FMath::Max(FMath::Lerp(ControlDurationByCharge.X, ControlDurationByCharge.Y, GetChargeAlpha(ChargeSeconds)), UE_KINDA_SMALL_NUMBER));
}

void UAbility_AttractOrb::HandleOrbDestroyed(AActor* DestroyedActor)
{
	if (Orb == DestroyedActor)
	{
		Orb = nullptr;
	}
	LaunchedOrb.Reset();
	if (IsActive())
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, true, false);
	}
}

void UAbility_AttractOrb::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo))
	{
		if (Orb)
		{
			Orb->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleOrbDestroyed);
		}
		if (AMoverAttractionActor* Attractor = LaunchedOrb.Get())
		{
			Attractor->OnDestroyed.RemoveDynamic(this, &ThisClass::HandleOrbDestroyed);
			LaunchedOrb.Reset();
			Attractor->Destroy();
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
