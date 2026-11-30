#include "MoverAbility/GrappleInputAbility.h"

#include "Actor/YanHookProjectile.h"
#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Grapple/YanGrappleAuthorityComponent.h"
#include "MoverLibrary/MoverGameplayLibrary.h"
#include "MoverLibrary/MoverQueryLibrary.h"
#include "MoverMode/Grappling/ChaosGrapplingExitCheck.h"
#include "TimerManager.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GrappleInputAbility)

UMoverGrappleInputAbility::UMoverGrappleInputAbility()
{
	FGameplayTagContainer Tags = GetAssetTags();
	Tags.AddTag(FGameplayTag::RequestGameplayTag(TEXT("Ability.Mover.Grappling")));
	SetAssetTags(Tags);
	InputAuthTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Grapple"));
	MaxAuthorizedDurationSeconds = 4.5f;
}

void UMoverGrappleInputAbility::ActivateMoverInput()
{
	ResetGrapple();

	const APawn* OwnerPawn = CachedMoverComp ? Cast<APawn>(CachedMoverComp->GetOwner()) : nullptr;
	if (!OwnerPawn || (!OwnerPawn->HasAuthority() && !OwnerPawn->IsLocallyControlled()))
	{
		return;
	}

	FVector ViewLocation;
	FVector ViewForward;
	if (!HookProjectileClass || !UMoverQueryLibrary::GetOwnerViewLocationAndForward(CachedMoverComp, ViewLocation, ViewForward))
	{
		K2_EndAbility();
		return;
	}

	AYanHookProjectile* Projectile = UMoverGameplayLibrary::SpawnHookProjectile(CachedMoverComp, HookProjectileClass, ViewLocation, ViewForward.Rotation());
	if (!IsValid(Projectile))
	{
		K2_EndAbility();
		return;
	}
	PendingProjectile = Projectile;

	if (OwnerPawn->HasAuthority())
	{
		ServerGrapple = UYanGrappleAuthorityComponent::TrackServerProjectile(Projectile, MaxGrapplingDurationSeconds, TargetPullSyncDelayMs * 0.001f);
		if (!ServerGrapple.IsValid())
		{
			K2_EndAbility();
			return;
		}
		// 远程技能拥有者已生成预测钩头，不再复制服务端钩头。
		if (!OwnerPawn->IsLocallyControlled())
		{
			Projectile->SetReplicates(false);
		}
	}

	Projectile->OnHookHit.AddUniqueDynamic(this, &UMoverGrappleInputAbility::HandleHookHit);
	Projectile->OnHookMissed.AddUniqueDynamic(this, &UMoverGrappleInputAbility::HandleHookMissed);
	Projectile->Launch(ViewForward, HookTravelSpeed);
}

void UMoverGrappleInputAbility::OnMoverComponentSetNative(UMoverComponent* OldMoverComp, UMoverComponent* NewMoverComp)
{
	if (IsValid(OldMoverComp))
	{
		OldMoverComp->OnPostFinalize.RemoveDynamic(this, &UMoverGrappleInputAbility::HandlePostFinalize);
		OldMoverComp->OnMovementModeChanged.RemoveDynamic(this, &UMoverGrappleInputAbility::HandleMovementModeChanged);
	}
	if (OldMoverComp)
	{
		ResetGrapple();
	}
	if (IsValid(NewMoverComp))
	{
		NewMoverComp->OnPostFinalize.AddUniqueDynamic(this, &UMoverGrappleInputAbility::HandlePostFinalize);
		NewMoverComp->OnMovementModeChanged.AddUniqueDynamic(this, &UMoverGrappleInputAbility::HandleMovementModeChanged);
	}
}

void UMoverGrappleInputAbility::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled)
{
	if (IsEndAbilityValid(Handle, ActorInfo) && ScopeLockCount == 0)
	{
		ResetGrapple();
	}
	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UMoverGrappleInputAbility::ResetGrapple()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(EndRequestTimer);
	}
	AYanHookProjectile* Projectile = PendingProjectile;
	PendingProjectile = nullptr;
	if (UYanGrappleAuthorityComponent* Authority = ServerGrapple.Get())
	{
		Authority->StopTrackingProjectile(Projectile);
	}
	ServerGrapple.Reset();
	if (IsValid(Projectile))
	{
		Projectile->OnHookHit.RemoveDynamic(this, &UMoverGrappleInputAbility::HandleHookHit);
		Projectile->OnHookMissed.RemoveDynamic(this, &UMoverGrappleInputAbility::HandleHookMissed);
		Projectile->Destroy();
	}
	HookedPawn.Reset();
	HookedMoverComp.Reset();
	AnchorPoint = FVector::ZeroVector;
	SelfPullStartSimTimeMs = -1.0;
	HookedTimeAccumSeconds = 0.f;
	bIsHooked = false;
	bHookedMoverPawn = false;
	bEndRequested = false;
}

void UMoverGrappleInputAbility::ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd)
{
	FYanCharacterInputs& Inputs = InputCmd.InputCollection.FindOrAddMutableDataByType<FYanCharacterInputs>();
	Inputs.bIsGrapplingActive = false;
	Inputs.bGrapplePullsTarget = false;
	if (!bIsHooked || bEndRequested)
	{
		return;
	}

	// SimTimeMs 是输入采样步长，不是绝对仿真时间戳。
	HookedTimeAccumSeconds += SimTimeMs * 0.001f;
	if (HookedTimeAccumSeconds >= MaxGrapplingDurationSeconds)
	{
		RequestEndAbility();
		return;
	}

	bool bPullSelf = true;
	bool bPullTarget = false;
	FVector MeetPoint = AnchorPoint;
	FVector HookLocation = AnchorPoint;
	if (bHookedMoverPawn)
	{
		const UCharacterMoverComponent* SelfMover = Cast<UCharacterMoverComponent>(MoverComp);
		const UCharacterMoverComponent* TargetMover = HookedMoverComp.Get();
		const APawn* TargetPawn = HookedPawn.Get();
		const AActor* Owner = SelfMover ? SelfMover->GetOwner() : nullptr;
		if (!Owner || !TargetMover || !TargetPawn)
		{
			RequestEndAbility();
			return;
		}

		const bool bSelfOnGround = SelfMover->IsOnGround();
		const bool bTargetOnGround = TargetMover->IsOnGround();
		bPullSelf = !(bSelfOnGround && !bTargetOnGround);
		bPullTarget = !(bTargetOnGround && !bSelfOnGround);
		const FVector SelfLocation = Owner->GetActorLocation();
		const FVector TargetLocation = TargetPawn->GetActorLocation();
		HookLocation = TargetLocation;
		Inputs.GrappleTargetLocation = TargetLocation;

		if (bPullSelf && bPullTarget)
		{
			MeetPoint = (SelfLocation + TargetLocation) * 0.5;
		}
		else
		{
			MeetPoint = bPullSelf ? TargetLocation : SelfLocation;
		}
		bPullSelf = bPullSelf && ShouldSelfPullYet(*MoverComp, bPullTarget);
	}

	Inputs.bIsGrapplingActive = bPullSelf;
	Inputs.bGrapplePullsTarget = bPullTarget;
	Inputs.GrappleAnchorPoint = MeetPoint;
	Inputs.GrappleHookLocation = HookLocation;
}

bool UMoverGrappleInputAbility::ShouldSelfPullYet(const UMoverComponent& MoverComp, bool bPullTarget)
{
	const double NowSimTimeMs = MoverComp.GetLastTimeStep().BaseSimTimeMs;
	if (SelfPullStartSimTimeMs < 0.0)
	{
		SelfPullStartSimTimeMs = bPullTarget ? NowSimTimeMs + TargetPullSyncDelayMs : NowSimTimeMs;
	}
	return NowSimTimeMs >= SelfPullStartSimTimeMs;
}

void UMoverGrappleInputAbility::HandleMovementModeChanged(const FName& PreviousMode, const FName& NewMode)
{
	static const FName GrapplingMode(TEXT("Grappling"));
	static const FName FallingMode(TEXT("Falling"));
	if (!bIsHooked || PreviousMode != GrapplingMode || NewMode != FallingMode || !IsValid(CachedMoverComp) || !IsLocallyControlled())
	{
		return;
	}

	const FYanCharacterInputs* Inputs = CachedMoverComp->GetLastInputCmd().InputCollection.FindDataByType<FYanCharacterInputs>();
	if (Inputs && Inputs->bIsGrapplingActive)
	{
		RequestEndAbility();
	}
}

void UMoverGrappleInputAbility::HandlePostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext&)
{
	if (!bIsHooked || bEndRequested || !IsValid(CachedMoverComp) || !IsLocallyControlled())
	{
		return;
	}

	const FMoverInputCmdContext& InputCmd = CachedMoverComp->GetLastInputCmd();
	const FYanCharacterInputs* Inputs = InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	if (Inputs && (Inputs->bIsGrapplingActive || Inputs->bGrapplePullsTarget)
		&& UChaosGrapplingExitCheck::IsHookOutsideForwardHemisphere(SyncState, InputCmd))
	{
		RequestEndAbility();
	}
}

void UMoverGrappleInputAbility::RequestEndAbility()
{
	if (bEndRequested)
	{
		return;
	}

	// 输入注入期间只停止发布意图，销毁投射物延迟到下一次游戏线程计时器更新。
	bEndRequested = true;
	if (UWorld* World = GetWorld())
	{
		EndRequestTimer = World->GetTimerManager().SetTimerForNextTick(this, &UMoverGrappleInputAbility::FlushEndRequest);
	}
}

void UMoverGrappleInputAbility::FlushEndRequest()
{
	if (bEndRequested)
	{
		K2_EndAbility();
	}
}

void UMoverGrappleInputAbility::HandleHookHit(AYanHookProjectile* Projectile, const FHitResult& Hit)
{
	if (Projectile != PendingProjectile.Get() || bEndRequested)
	{
		return;
	}

	bIsHooked = true;
	AnchorPoint = Hit.ImpactPoint;
	APawn* TargetPawn = Cast<APawn>(Hit.GetActor());
	UCharacterMoverComponent* TargetMover = TargetPawn ? TargetPawn->FindComponentByClass<UCharacterMoverComponent>() : nullptr;
	bHookedMoverPawn = TargetMover != nullptr;
	HookedPawn = bHookedMoverPawn ? TargetPawn : nullptr;
	HookedMoverComp = TargetMover;
}

void UMoverGrappleInputAbility::HandleHookMissed(AYanHookProjectile* Projectile)
{
	if (Projectile == PendingProjectile.Get())
	{
		K2_EndAbility();
	}
}
