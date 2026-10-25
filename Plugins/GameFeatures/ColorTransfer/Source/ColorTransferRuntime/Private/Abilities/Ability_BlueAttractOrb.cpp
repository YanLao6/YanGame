#include "Abilities/Ability_BlueAttractOrb.h"

#include "AbilitySystemComponent.h"
#include "Abilities/Ability_ColorShot.h"
#include "Abilities/Ability_ColorCharge.h"
#include "Actors/ColorAttractOrb.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Ability_BlueAttractOrb)

UAbility_BlueAttractOrb::UAbility_BlueAttractOrb(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	OrbSocket = TEXT("weapon_r");
	OrbClass = AColorAttractOrb::StaticClass();
}

bool UAbility_BlueAttractOrb::CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* TargetTags, FGameplayTagContainer* OptionalRelevantTags) const
{
	return Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags)
		&& UAbility_ColorCharge::CanChargeForAvatar(ActorInfo->AvatarActor.Get());
}

void UAbility_BlueAttractOrb::OnChargeReleased(float ChargeSeconds)
{
	// 操控阶段左键用于推球，不能同时发射颜色射线
	if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
	{
		ASC->AddLooseGameplayTag(Status_ColorShotBlocked);
		bBlockingColorShot = true;
	}

	Super::OnChargeReleased(ChargeSeconds);
}

void UAbility_BlueAttractOrb::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo))
	{
		if (bBlockingColorShot)
		{
			bBlockingColorShot = false;
			if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
			{
				ASC->RemoveLooseGameplayTag(Status_ColorShotBlocked);
			}
		}
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
