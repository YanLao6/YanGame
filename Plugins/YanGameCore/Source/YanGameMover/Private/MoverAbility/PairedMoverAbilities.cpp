#include "MoverAbility/PairedMoverAbilities.h"

#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "GameplayEffect.h"
#include "GameFramework/Pawn.h"
#include "MoverLibrary/MoverGameplayLibrary.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedMoverAbilities)

UMoverClinchInputAbility::UMoverClinchInputAbility()
{
	InputAuthTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Clinch"));
	MaxAuthorizedDurationSeconds = 8.5f;
}

void UMoverClinchInputAbility::ActivateMoverInput()
{
	bClinchActive = false;
	UCharacterMoverComponent* Mover = Cast<UCharacterMoverComponent>(CachedMoverComp.Get());
	const APawn* OwnerPawn = Mover ? Cast<APawn>(Mover->GetOwner()) : nullptr;
	// 未本地控制的服务端仍保持激活，以建立持续授权窗口。
	if (!OwnerPawn || !OwnerPawn->IsLocallyControlled() || Mover->GetVelocity().Size2D() < MinImpactSpeed)
	{
		return;
	}

	FVector AnchorPoint;
	bClinchActive = UMoverTargetingLibrary::FindClinchTarget(Mover, SearchRadius, ImpactHalfAngle, SurfaceClearance, AnchorPoint) != nullptr;
}

void UMoverClinchInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

void UMoverClinchInputAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		bClinchActive = false;
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMoverClinchInputAbility::ProduceMoverInput_Implementation(UMoverComponent*, int32, FMoverInputCmdContext& InputCmd)
{
	InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>().bWantsToClinch = bClinchActive;
}

void UMoverBreakFreeInputAbility::ActivateMoverInput()
{
	if (CachedMoverComp)
	{
		UMoverGameplayLibrary::ReleaseGrabbedState(CachedMoverComp->GetOwner());
	}
}

void UMoverBreakFreeInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

UMoverWallGrindInputAbility::UMoverWallGrindInputAbility()
{
	InputAuthTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.WallGrind"));
	MaxAuthorizedDurationSeconds = 8.5f;
}

void UMoverWallGrindInputAbility::ActivateMoverInput()
{
	const APawn* OwnerPawn = CachedMoverComp ? Cast<APawn>(CachedMoverComp->GetOwner()) : nullptr;
	bGrindHeld = OwnerPawn && OwnerPawn->IsLocallyControlled();
}

void UMoverWallGrindInputAbility::OnServerInputWindowOpenedNative()
{
	const APawn* OwnerPawn = CachedMoverComp ? Cast<APawn>(CachedMoverComp->GetOwner()) : nullptr;
	if (OwnerPawn && OwnerPawn->HasAuthority())
	{
		UMoverTargetingLibrary::OpenWallGrindWindow(CachedMoverComp, SearchRadius, ImpactHalfAngle, MinImpactSpeed, WallProbeDistance, PairSeparation,
			PathStepDistance, Deceleration, MaxPathPoints, GrindDelayMs, StunEffect, GrabbedEffect);
	}
}

void UMoverWallGrindInputAbility::K2_InputReleased_Implementation()
{
	K2_EndAbility();
}

void UMoverWallGrindInputAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	const bool bShouldClose = IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0;
	UMoverComponent* WindowMover = CachedMoverComp;
	if (bShouldClose)
	{
		bGrindHeld = false;
		UMoverTargetingLibrary::CloseWallGrindWindow(WindowMover);
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMoverWallGrindInputAbility::OnMoverComponentSetNative(UMoverComponent* OldMoverComp, UMoverComponent*)
{
	bGrindHeld = false;
	UMoverTargetingLibrary::CloseWallGrindWindow(OldMoverComp);
}

void UMoverWallGrindInputAbility::ProduceMoverInput_Implementation(UMoverComponent*, int32, FMoverInputCmdContext& InputCmd)
{
	InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>().bWantsToWallGrind = bGrindHeld;
}
