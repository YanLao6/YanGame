#include "SukunaSlash/GameplayAbility_SukunaTimeSlow.h"

#include "AbilitySystemComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"
#include "SukunaSlash/SukunaSlashGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_SukunaTimeSlow)

DEFINE_LOG_CATEGORY_STATIC(LogSukunaTimeSlowAbility, Log, All);

UGameplayAbility_SukunaTimeSlow::UGameplayAbility_SukunaTimeSlow(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;

	TimeSlowStartCueTag = SukunaSlashGameplayTags::GameplayCue_ShinjukuShowdown_SukunaSlash_TimeSlowStart;
	TimeSlowEndCueTag = SukunaSlashGameplayTags::GameplayCue_ShinjukuShowdown_SukunaSlash_TimeSlowEnd;

	FGameplayTagContainer AssetTags;
	AssetTags.AddTag(SukunaSlashGameplayTags::Ability_ShinjukuShowdown_SukunaTimeSlow);
	SetAssetTags(AssetTags);
}

void UGameplayAbility_SukunaTimeSlow::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	if (HasAuthority(&ActivationInfo))
	{
		UWorld* World = GetWorld();
		UChaosSlashDestructionSubsystem* DestructionSubsystem = (World != nullptr)
			? World->GetSubsystem<UChaosSlashDestructionSubsystem>()
			: nullptr;
		if (DestructionSubsystem != nullptr)
		{
			const AActor* AvatarActor = GetAvatarActorFromActorInfo();
			const FVector Origin = IsValid(AvatarActor) ? AvatarActor->GetActorLocation() : FVector::ZeroVector;
			const bool bNowActive = DestructionSubsystem->ToggleDebrisTimeDilation(Origin, DestructionProfileOverride.Get());

			if (UAbilitySystemComponent* ASC = GetAbilitySystemComponentFromActorInfo())
			{
				const FGameplayTag& CueTag = bNowActive ? TimeSlowStartCueTag : TimeSlowEndCueTag;
				if (CueTag.IsValid())
				{
					FGameplayCueParameters CueParams;
					CueParams.Location = Origin;
					CueParams.Instigator = const_cast<AActor*>(AvatarActor);
					ASC->ExecuteGameplayCue(CueTag, CueParams);
				}
			}

			UE_LOGF(LogSukunaTimeSlowAbility, Log,
				"UGameplayAbility_SukunaTimeSlow toggled debris time dilation -> %hs (Avatar=%ls).",
				bNowActive ? "ACTIVE" : "RELEASED",
				*GetNameSafe(AvatarActor));
		}
		else
		{
			UE_LOGF(LogSukunaTimeSlowAbility, Warning,
				"UGameplayAbility_SukunaTimeSlow failed to find UChaosSlashDestructionSubsystem.");
		}
	}

	EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
}
