#include "MoverAbility/BasicMoverAbilities.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "GameplayEffect.h"
#include "GameFramework/Actor.h"
#include "MoverDataModelTypes.h"
#include "MoverLibrary/MoverQueryLibrary.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverModifier/YanSprintModifier.h"
#include "YanMoverComponent.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BasicMoverAbilities)

void UMoverJumpInputAbility::ActivateMoverInput()
{
	bJumpJustPressed = true;
	bJumpPressed = true;
}

void UMoverJumpInputAbility::K2_InputReleased_Implementation()
{
	bJumpPressed = false;
	K2_EndAbility();
}

void UMoverJumpInputAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		bJumpPressed = false;
		// 普通松手早于采样也须保留起跳脉冲；只有取消才丢弃尚未投递的脉冲。
		if (bWasCancelled)
		{
			bJumpJustPressed = false;
		}
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMoverJumpInputAbility::ProduceMoverInput_Implementation(UMoverComponent*, int32, FMoverInputCmdContext& InputCmd)
{
	FCharacterDefaultInputs& Inputs = InputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
	Inputs.bIsJumpJustPressed = bJumpJustPressed;
	Inputs.bIsJumpPressed = bJumpPressed;
	bJumpJustPressed = false;
}

void UMoverCrouchInputAbility::ActivateMoverInput()
{
	UCharacterMoverComponent* CharacterMover = Cast<UCharacterMoverComponent>(CachedMoverComp.Get());
	if (!CharacterMover)
	{
		K2_EndAbility();
		return;
	}

	if (CharacterMover->IsCrouching())
	{
		CharacterMover->UnCrouch();
	}
	else
	{
		CharacterMover->Crouch();
	}
}

void UMoverCrouchInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

UMoverSlideInputAbility::UMoverSlideInputAbility()
{
	ReplicationPolicy = EGameplayAbilityReplicationPolicy::ReplicateYes;
}

void UMoverSlideInputAbility::ActivateMoverInput()
{
	bSlidePressed = true;
	SetCrouchIntent(true);
}

void UMoverSlideInputAbility::K2_InputReleased_Implementation()
{
	bSlidePressed = false;
	K2_EndAbility();
}

void UMoverSlideInputAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		bSlidePressed = false;
		SetCrouchIntent(false);
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMoverSlideInputAbility::ProduceMoverInput_Implementation(UMoverComponent*, int32, FMoverInputCmdContext& InputCmd)
{
	FYanCharacterInputs& Inputs = InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	Inputs.bWantsToSlide = bSlidePressed;
	Inputs.bWantsToDetachFromWall = bSlidePressed;
}

void UMoverSlideInputAbility::SetCrouchIntent(bool bWantsToCrouch)
{
	if (UCharacterMoverComponent* CharacterMover = Cast<UCharacterMoverComponent>(CachedMoverComp.Get()))
	{
		if (bWantsToCrouch)
		{
			CharacterMover->Crouch();
		}
		else
		{
			CharacterMover->UnCrouch();
		}
	}
}

UMoverSprintInputAbility::UMoverSprintInputAbility()
{
	ActivationBlockedTags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Status.SprintLocked")));
}

void UMoverSprintInputAbility::ActivateMoverInput()
{
	bPendingSprintStart = true;
}

void UMoverSprintInputAbility::K2_InputReleased_Implementation()
{
	// 松手只结束技能，待起跑仍由非激活期的输入源继续投递。
	K2_EndAbility();
}

void UMoverSprintInputAbility::ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32, FMoverInputCmdContext& InputCmd)
{
	if (bPendingSprintStart && MoverComp && MoverComp->HasGameplayTag(Mover_IsSprinting, /*bExactMatch=*/true))
	{
		bPendingSprintStart = false;
	}
	InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>().bIsSprintJustPressed = bPendingSprintStart;
}

UMoverAirDashInputAbility::UMoverAirDashInputAbility()
{
	InputAuthTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.AirDash"));
}

void UMoverAirDashInputAbility::ActivateMoverInput()
{
	PendingDashRequestId = AllocatePulseRequestId(PendingDashActivationId);
}

void UMoverAirDashInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

void UMoverAirDashInputAbility::ProduceMoverInput_Implementation(UMoverComponent*, int32, FMoverInputCmdContext& InputCmd)
{
	FYanCharacterInputs& Inputs = InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	Inputs.bWantsToAirDash = PendingDashRequestId != 0;
	Inputs.AirDashRequestId = PendingDashRequestId;
	Inputs.AirDashActivationId = PendingDashActivationId;
	PendingDashRequestId = 0;
	PendingDashActivationId = 0;
}

UMoverBlinkInputAbility::UMoverBlinkInputAbility()
{
	InputAuthTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Blink"));
}

void UMoverBlinkInputAbility::ActivateMoverInput()
{
	FVector ViewLocation;
	FVector ViewForward;
	if (!UMoverQueryLibrary::GetOwnerViewLocationAndForward(CachedMoverComp, ViewLocation, ViewForward))
	{
		return;
	}

	FVector Direction = ViewForward.GetSafeNormal2D();
	if (Direction.IsNearlyZero())
	{
		const AActor* Owner = CachedMoverComp->GetOwner();
		if (!Owner)
		{
			return;
		}
		Direction = Owner->GetActorForwardVector().GetSafeNormal2D();
	}

	FVector TargetPoint;
	if (UMoverTargetingLibrary::SweepBlinkTarget(CachedMoverComp, Direction, BlinkDistance, TargetPoint))
	{
		PendingTargetPoint = TargetPoint;
		PendingBlinkRequestId = AllocatePulseRequestId(PendingBlinkActivationId);
	}
}

void UMoverBlinkInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

void UMoverBlinkInputAbility::OnMoverComponentSetNative(UMoverComponent* OldMoverComp, UMoverComponent* NewMoverComp)
{
	if (UYanMoverComponent* OldMover = Cast<UYanMoverComponent>(OldMoverComp); IsValid(OldMover))
	{
		OldMover->OnBlinkFinished.RemoveDynamic(this, &UMoverBlinkInputAbility::ApplyBlinkRecovery);
	}
	PendingBlinkRequestId = 0;
	PendingBlinkActivationId = 0;

	UYanMoverComponent* NewMover = Cast<UYanMoverComponent>(NewMoverComp);
	const AActor* Owner = IsValid(NewMover) ? NewMover->GetOwner() : nullptr;
	if (Owner && Owner->HasAuthority() && RecoveryEffect)
	{
		NewMover->OnBlinkFinished.AddUniqueDynamic(this, &UMoverBlinkInputAbility::ApplyBlinkRecovery);
	}
}

void UMoverBlinkInputAbility::ApplyBlinkRecovery(int32 RequestId)
{
	AActor* Avatar = GetAvatarActorFromActorInfo();
	if (RequestId <= 0 || !IsValid(Avatar) || !Avatar->HasAuthority() || !IsValid(CachedMoverComp) || CachedMoverComp->GetOwner() != Avatar || !RecoveryEffect)
	{
		return;
	}

	if (UAbilitySystemComponent* ASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Avatar))
	{
		const FGameplayEffectSpecHandle Spec = ASC->MakeOutgoingSpec(RecoveryEffect, 1.f, ASC->MakeEffectContext());
		if (Spec.IsValid())
		{
			ASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
		}
	}
}

void UMoverBlinkInputAbility::ProduceMoverInput_Implementation(UMoverComponent*, int32, FMoverInputCmdContext& InputCmd)
{
	FYanCharacterInputs& Inputs = InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	Inputs.bWantsToBlink = PendingBlinkRequestId != 0;
	Inputs.BlinkRequestId = PendingBlinkRequestId;
	Inputs.BlinkActivationId = PendingBlinkActivationId;
	if (PendingBlinkRequestId != 0)
	{
		Inputs.BlinkTargetPoint = PendingTargetPoint;
	}
	PendingBlinkRequestId = 0;
	PendingBlinkActivationId = 0;
}

UMoverGrappleCancelInputAbility::UMoverGrappleCancelInputAbility()
{
	FGameplayTagContainer Tags = GetAssetTags();
	Tags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Mover.GrapplingCancel")));
	SetAssetTags(Tags);
}

void UMoverGrappleCancelInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}
