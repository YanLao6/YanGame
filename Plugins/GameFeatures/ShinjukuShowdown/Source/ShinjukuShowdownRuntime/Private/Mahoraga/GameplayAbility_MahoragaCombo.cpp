#include "Mahoraga/GameplayAbility_MahoragaCombo.h"

#include "Abilities/Tasks/AbilityTask_PlayMontageAndWait.h"
#include "Animation/AnimMontage.h"
#include "Combo/ComboComponent.h"
#include "Engine/World.h"
#include "Mahoraga/Mahoraga.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_MahoragaCombo)

void UGameplayAbility_MahoragaStrike::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	AMahoraga* Avatar = Cast<AMahoraga>(GetAvatarActorFromActorInfo());
	UWorld* World = GetWorld();
	if (!IsValid(Avatar) || !World)
	{
		K2_EndAbility();
		return;
	}
	Pawn = Avatar;

	if (Montage)
	{
		UAbilityTask_PlayMontageAndWait* Task = UAbilityTask_PlayMontageAndWait::CreatePlayMontageAndWaitProxy(this, TEXT("Combo"), Montage);
		Task->ReadyForActivation();
		if (!IsActive())
		{
			return;
		}
	}

	FTimerManager& Timers = World->GetTimerManager();
	Timers.SetTimer(HitTimer, this, &ThisClass::ApplyHit, FMath::Max(HitDelay, 0.01f));
	Timers.SetTimer(WindowTimer, this, &ThisClass::OpenWindow, FMath::Max(WindowStart, HitDelay + 0.01f));
	Timers.SetTimer(EndTimer, this, &ThisClass::FinishStrike, FMath::Max(Duration, WindowStart + 0.01f));
}

void UGameplayAbility_MahoragaStrike::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		TGuardValue<bool> EndingGuard(bIsAbilityEnding, true);
		if (UWorld* World = GetWorld())
		{
			FTimerManager& Timers = World->GetTimerManager();
			Timers.ClearTimer(HitTimer);
			Timers.ClearTimer(WindowTimer);
			Timers.ClearTimer(EndTimer);
		}
		if (AMahoraga* Avatar = Pawn.Get(); Avatar && Avatar->Combo)
		{
			Avatar->Combo->SetComboWindow(false);
		}
		Pawn.Reset();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_MahoragaStrike::ApplyHit()
{
	if (AMahoraga* Avatar = Pawn.Get())
	{
		Avatar->PerformMeleeAttack(DamageEffect, Range, Radius);
	}
}

void UGameplayAbility_MahoragaStrike::OpenWindow()
{
	if (AMahoraga* Avatar = Pawn.Get(); Avatar && Avatar->Combo)
	{
		Avatar->Combo->SetComboWindow(true);
	}
}

void UGameplayAbility_MahoragaStrike::FinishStrike()
{
	K2_EndAbility();
}

void UGameplayAbility_MahoragaTransition::ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive())
	{
		return;
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(EndTimer, this, &ThisClass::FinishTransition, FMath::Max(Duration, 0.01f));
	}
	else
	{
		K2_EndAbility();
	}
}

void UGameplayAbility_MahoragaTransition::EndAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo,
	FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(EndTimer);
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_MahoragaTransition::FinishTransition()
{
	K2_EndAbility();
}
