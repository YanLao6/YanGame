#include "PairedMovement/GameplayAbility_PairedActionBase.h"

#include "Abilities/Tasks/AbilityTask_WaitInputRelease.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "PairedMovement/PairedSceneActorComponent.h"
#include "TargetingSystem/TargetingPreset.h"
#include "TargetingSystem/TargetingSubsystem.h"
#include "TimerManager.h"
#include "Types/TargetingSystemTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_PairedActionBase)

DEFINE_LOG_CATEGORY_STATIC(LogPairedActionBase, Log, All);

namespace PairedActionInternal
{
	constexpr int32 MaxTargetServerFrameLead = 12;
	constexpr float TargetDataWaitTimeoutSeconds = 0.2f;
	constexpr float FrameWaitTimeoutSeconds = 0.25f;
	constexpr float WatchdogExtraSeconds = 0.8f;
	constexpr float GracefulStopFallbackExtraSeconds = 0.45f;

	bool IsPairedPawnDeadOrDying(const APawn& Pawn)
	{
		const UYanHealthComponent* HealthComp = UYanHealthComponent::FindHealthComponent(&Pawn);
		return IsValid(HealthComp) && HealthComp->IsDeadOrDying();
	}

	bool IsPawnInPairedMovement(const APawn& Pawn)
	{
		if (const UMoverComponent* MoverComp = Pawn.FindComponentByClass<UMoverComponent>())
		{
			if (MoverComp->HasGameplayTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement, false))
			{
				return true;
			}
			const FMoverTimeStep& LastTimeStep = MoverComp->GetLastTimeStep();
			if (const FPairedMovementSyncState* SyncState = MoverComp->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
				SyncState && SyncState->IsActive(LastTimeStep))
			{
				return true;
			}
		}
		if (const UPairedSceneActorComponent* SceneComp = Pawn.FindComponentByClass<UPairedSceneActorComponent>())
		{
			if (SceneComp->IsInActiveScene())
			{
				return true;
			}
		}
		return false;
	}
}

bool UPairedMovementTargetingFilter::ShouldFilterCandidate(const APawn* Leader, const APawn* Candidate) const
{
	if (!IsValid(Leader) || !IsValid(Candidate) || Leader == Candidate)
	{
		return true;
	}

	if (PairedActionInternal::IsPairedPawnDeadOrDying(*Leader) || PairedActionInternal::IsPairedPawnDeadOrDying(*Candidate))
	{
		return true;
	}

	if (bPlayersOnly && !Candidate->IsPlayerControlled() && (Leader->HasAuthority() || Candidate->GetPlayerState() == nullptr))
	{
		return true;
	}

	if (PairedActionInternal::IsPawnInPairedMovement(*Candidate))
	{
		return true;
	}

	const bool bUseServerLeeway = Leader->HasAuthority() && Leader->IsPlayerControlled() && !Leader->IsLocallyControlled();
	const float EffectiveRange = bUseServerLeeway ? RemoteAuthorityRangeCm : RangeCm;
	const float EffectiveHalfAngle = bUseServerLeeway ? RemoteAuthorityMaxHalfAngleDegrees : MaxHalfAngleDegrees;

	const FVector Delta = Candidate->GetActorLocation() - Leader->GetActorLocation();
	if (FMath::Abs(Delta.Z) > MaxVerticalDeltaCm)
	{
		return true;
	}

	if (Delta.SizeSquared2D() > FMath::Square(static_cast<double>(EffectiveRange)))
	{
		return true;
	}

	const FVector Direction2D = Delta.GetSafeNormal2D();
	if (!Direction2D.IsNearlyZero())
	{
		const FVector AimForward = UGameplayAbility_PairedActionBase::GetPawnHorizontalForward(*Leader);
		const double MinForwardDot = FMath::Cos(FMath::DegreesToRadians(static_cast<double>(EffectiveHalfAngle)));
		if (FVector::DotProduct(AimForward, Direction2D) < MinForwardDot)
		{
			return true;
		}
	}

	if (bRequireLineOfSight)
	{
		if (!UMoverTargetingLibrary::HasLineOfSightToTarget(Leader, Leader->GetPawnViewLocation(), Candidate, Candidate->GetActorLocation()))
		{
			return true;
		}
	}

	return false;
}

bool UPairedMovementTargetingFilter::ShouldFilterTarget(const FTargetingRequestHandle& TargetingHandle, const FTargetingDefaultResultData& TargetData) const
{
	const FTargetingSourceContext* Context = FTargetingSourceContext::Find(TargetingHandle);
	const APawn* Leader = Context ? Cast<APawn>(Context->SourceActor.Get()) : nullptr;
	const APawn* Candidate = Cast<APawn>(TargetData.HitResult.GetActor());
	return ShouldFilterCandidate(Leader, Candidate);
}

UGameplayAbility_PairedActionBase::UGameplayAbility_PairedActionBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy = EModularAbilityActivationPolicy::OnInputTriggered;
	bAutoCommitCooldownOnEnd = false;
}

FVector UGameplayAbility_PairedActionBase::GetPawnHorizontalForward(const APawn& Pawn)
{
	if (Pawn.IsLocallyControlled() && Pawn.GetController() != nullptr)
	{
		const FVector ControlFwd = Pawn.GetControlRotation().Vector().GetSafeNormal2D();
		if (!ControlFwd.IsNearlyZero())
		{
			return ControlFwd;
		}
	}

	if (const UMoverComponent* MoverComp = Pawn.FindComponentByClass<UMoverComponent>())
	{
		if (const FCharacterDefaultInputs* CharInputs = MoverComp->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>())
		{
			const FVector MoverControlFwd = CharInputs->ControlRotation.Vector().GetSafeNormal2D();
			if (!MoverControlFwd.IsNearlyZero())
			{
				return MoverControlFwd;
			}
		}
	}

	const FVector ActorFwd = Pawn.GetActorForwardVector().GetSafeNormal2D();
	return ActorFwd.IsNearlyZero() ? FVector::ForwardVector : ActorFwd;
}

bool UGameplayAbility_PairedActionBase::CanActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayTagContainer* SourceTags,
	const FGameplayTagContainer* TargetTags,
	FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}

	const APawn* Leader = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Leader) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		return false;
	}

	if (PairedActionInternal::IsPairedPawnDeadOrDying(*Leader) || PairedActionInternal::IsPawnInPairedMovement(*Leader))
	{
		return false;
	}

	const UMoverComponent* MoverComp = Leader->FindComponentByClass<UMoverComponent>();
	const UPairedSceneActorComponent* SceneComp = Leader->FindComponentByClass<UPairedSceneActorComponent>();
	if (!IsValid(MoverComp) || !IsValid(SceneComp))
	{
		return false;
	}

	return true;
}

void UGameplayAbility_PairedActionBase::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	const uint32 RequestSerial = ++TargetingRequestSerial;
	bInputReleasedEarly = false;
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingTargetingSync();
		StopActivePairedSession(TEXT("Reactivated"), /*bCompletedNaturally=*/false);
	}

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	APawn* Leader = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Leader) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		UE_LOGF(LogPairedActionBase, Warning,
			"UGameplayAbility_PairedActionBase::ActivateAbility aborted: missing Leader, SceneAsset or TargetingPreset.");
		EndAbility(Handle, ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	if (bEndOnInputRelease)
	{
		if (UAbilityTask_WaitInputRelease* WaitReleaseTask = UAbilityTask_WaitInputRelease::WaitInputRelease(this, /*bTestAlreadyReleased=*/true))
		{
			WaitReleaseTask->OnRelease.AddDynamic(this, &ThisClass::OnInputReleased);
			WaitReleaseTask->ReadyForActivation();
		}
	}

	UAbilitySystemComponent* ASC = ActorInfo->AbilitySystemComponent.Get();
	if (!HasAuthority(&ActivationInfo))
	{
		if (IsValid(ASC) && ActorInfo->IsLocallyControlled())
		{
			const UMoverComponent* LeaderMover = Leader->FindComponentByClass<UMoverComponent>();
			FPairedMovementActivationTargetData* ActivationData = new FPairedMovementActivationTargetData();
			ActivationData->TargetServerFrame = (IsValid(LeaderMover) && LeaderMover->IsBackendAsync())
				? LeaderMover->GetLastTimeStep().ServerFrame
				: INDEX_NONE;

			FGameplayAbilityTargetDataHandle TargetDataHandle;
			TargetDataHandle.Add(ActivationData);
			ASC->CallServerSetReplicatedTargetData(Handle, ActivationInfo.GetActivationPredictionKey(), TargetDataHandle, FGameplayTag(), ASC->ScopedPredictionKey);
		}

		ExecutePairedTargeting(RequestSerial);
		return;
	}

	if (ActorInfo->IsLocallyControlled() || !IsValid(ASC))
	{
		ExecutePairedTargeting(RequestSerial);
		return;
	}

	PendingTargetDataASC = ASC;
	PendingTargetDataSpecHandle = Handle;
	PendingTargetDataPredictionKey = ActivationInfo.GetActivationPredictionKey();
	PendingTargetingRequestSerial = RequestSerial;
	PendingTargetDataDelegateHandle = ASC->AbilityTargetDataSetDelegate(Handle, PendingTargetDataPredictionKey)
		.AddUObject(this, &ThisClass::OnActivationTargetDataSet, RequestSerial);

	if (const UWorld* World = GetWorld())
	{
		const FTimerDelegate TimeoutDelegate = FTimerDelegate::CreateUObject(this, &ThisClass::OnTargetingSyncTimeout, RequestSerial);
		World->GetTimerManager().SetTimer(TargetDataWaitTimer, TimeoutDelegate, PairedActionInternal::TargetDataWaitTimeoutSeconds, false);
	}

	ASC->CallReplicatedTargetDataDelegatesIfSet(Handle, PendingTargetDataPredictionKey);
}

void UGameplayAbility_PairedActionBase::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const bool bReplicateEndAbility,
	const bool bWasCancelled)
{
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingTargetingSync();
		StopActivePairedSession(bWasCancelled ? TEXT("AbilityCancelled") : TEXT("AbilityEnded"), /*bCompletedNaturally=*/!bWasCancelled);
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

bool UGameplayAbility_PairedActionBase::BuildSessionMotionParams(APawn& Leader, APawn& Follower, FPairedMovementMotionParams& OutParams) const
{
	OutParams = FPairedMovementMotionParams();
	return true;
}

void UGameplayAbility_PairedActionBase::BuildSceneSessionConfig(
	APawn& Leader,
	APawn& Follower,
	const FPairedMovementMotionParams& EffectiveParams,
	FPairedSceneSessionConfig& OutConfig) const
{
	OutConfig.Reset();
	OutConfig.BaseSceneAsset = SceneAsset;
	OutConfig.bLoopBaseScene = bLoopSceneAnimation;
	OutConfig.bHoldEndPoseUntilMoverExit = bHoldEndPoseUntilMoverExit;
	OutConfig.ActiveCameraShot = ActiveCameraShot;
}

void UGameplayAbility_PairedActionBase::OnPairedInputReleased(const float TimeHeld)
{
	if (bSessionRunning)
	{
		RequestGracefulSessionStop(TEXT("InputReleased"));
	}
	else if (!PendingTargetDataASC.IsValid() && !PendingFrameWaitMover.IsValid())
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
	}
}

void UGameplayAbility_PairedActionBase::OnPairedSessionStopping(
	APawn* Leader,
	APawn* Follower,
	const bool bCompletedNaturally,
	const TCHAR* Reason)
{
	if (!bCompletedNaturally || !IsValid(Leader) || !Leader->HasAuthority() || !IsValid(Follower))
	{
		return;
	}

	if (OnFinishTargetGameplayEffect)
	{
		const FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(OnFinishTargetGameplayEffect, GetAbilityLevel());
		if (SpecHandle.IsValid())
		{
			const FGameplayAbilityTargetDataHandle TargetData = UAbilitySystemBlueprintLibrary::AbilityTargetDataFromActor(Follower);
			ApplyGameplayEffectSpecToTarget(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), GetCurrentActivationInfo(), SpecHandle, TargetData);
		}
	}

	if (OnFinishGameplayCueTag.IsValid())
	{
		UAbilitySystemComponent* CueASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Follower);
		if (!IsValid(CueASC))
		{
			CueASC = GetAbilitySystemComponentFromActorInfo();
		}
		if (IsValid(CueASC))
		{
			FGameplayEffectContextHandle CueCtx = CueASC->MakeEffectContext();
			CueCtx.AddInstigator(Leader, Leader);
			CueCtx.AddOrigin(Follower->GetActorLocation());
			CueASC->ExecuteGameplayCue(OnFinishGameplayCueTag, CueCtx);
		}
	}
}

void UGameplayAbility_PairedActionBase::OnInputReleased(const float TimeHeld)
{
	if (!IsActive() || !bEndOnInputRelease)
	{
		return;
	}

	UE_LOGF(LogPairedActionBase, Log,
		"UGameplayAbility_PairedActionBase::OnInputReleased triggered. Class=%ls TimeHeld=%.3f SessionRunning=%d",
		*GetClass()->GetName(),
		TimeHeld,
		bSessionRunning ? 1 : 0);

	bInputReleasedEarly = true;
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	if (HasAuthority(&ActivationInfo))
	{
		OnPairedInputReleased(TimeHeld);
	}
}

void UGameplayAbility_PairedActionBase::OnLeaderLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent)
{
	if (!IsActive() || !bSessionRunning || SceneActorComponent != ActiveLeaderSceneComp.Get())
	{
		return;
	}

	if (const UPairedSceneActorComponent* LeaderSceneComp = ActiveLeaderSceneComp.Get();
		IsValid(LeaderSceneComp) && LeaderSceneComp->IsSwitchingPairedScene())
	{
		return;
	}

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	if (HasAuthority(&ActivationInfo))
	{
		UE_LOGF(LogPairedActionBase, Log,
			"UGameplayAbility_PairedActionBase::OnLeaderLeftScene ending session. SessionId=%llu",
			ActiveSessionId);
		StopActivePairedSession(TEXT("LeaderLeftScene"), /*bCompletedNaturally=*/true);
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
	}
}

void UGameplayAbility_PairedActionBase::OnParticipantEndPlay(AActor* Actor, const EEndPlayReason::Type Reason)
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedActionBase, Warning,
		"UGameplayAbility_PairedActionBase::OnParticipantEndPlay aborting session. Actor=%ls SessionId=%llu",
		*GetNameSafe(Actor),
		ActiveSessionId);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(TEXT("ParticipantEndPlay"), /*bCompletedNaturally=*/false);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
}

void UGameplayAbility_PairedActionBase::OnParticipantDeathStarted(AActor* OwningActor)
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedActionBase, Log,
		"UGameplayAbility_PairedActionBase::OnParticipantDeathStarted aborting session. Actor=%ls SessionId=%llu",
		*GetNameSafe(OwningActor),
		ActiveSessionId);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(TEXT("ParticipantDeath"), /*bCompletedNaturally=*/false);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
}

void UGameplayAbility_PairedActionBase::OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
{
	const uint32 RequestSerial = PendingTargetingRequestSerial;
	if (!IsActive() || RequestSerial == 0 || RequestSerial != TargetingRequestSerial)
	{
		CancelPendingTargetingSync();
		return;
	}

	const UMoverComponent* LeaderMover = PendingFrameWaitMover.Get();
	if (!IsValid(LeaderMover) || LeaderMover->GetLastTimeStep().ServerFrame >= PendingTargetServerFrame)
	{
		CancelPendingTargetingSync();
		ExecutePairedTargeting(RequestSerial);
	}
}

void UGameplayAbility_PairedActionBase::OnActivationTargetDataSet(
	const FGameplayAbilityTargetDataHandle& TargetDataHandle,
	FGameplayTag ApplicationTag,
	const uint32 RequestSerial)
{
	if (!IsActive() || RequestSerial != TargetingRequestSerial)
	{
		return;
	}

	int32 TargetServerFrame = INDEX_NONE;
	for (int32 Index = 0; Index < TargetDataHandle.Num(); ++Index)
	{
		if (const FGameplayAbilityTargetData* Data = TargetDataHandle.Get(Index);
			Data && Data->GetScriptStruct() == FPairedMovementActivationTargetData::StaticStruct())
		{
			TargetServerFrame = static_cast<const FPairedMovementActivationTargetData*>(Data)->TargetServerFrame;
			break;
		}
	}

	UAbilitySystemComponent* ASC = PendingTargetDataASC.Get();
	const FGameplayAbilitySpecHandle SpecHandle = PendingTargetDataSpecHandle;
	const FPredictionKey PredictionKey = PendingTargetDataPredictionKey;
	CancelPendingTargetingSync();
	if (IsValid(ASC))
	{
		ASC->ConsumeClientReplicatedTargetData(SpecHandle, PredictionKey);
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	APawn* Leader = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	UMoverComponent* LeaderMover = IsValid(Leader) ? Leader->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!IsValid(LeaderMover) || !LeaderMover->IsBackendAsync() || TargetServerFrame == INDEX_NONE)
	{
		ExecutePairedTargeting(RequestSerial);
		return;
	}

	const int32 CurrentServerFrame = LeaderMover->GetLastTimeStep().ServerFrame;
	if (TargetServerFrame <= CurrentServerFrame)
	{
		ExecutePairedTargeting(RequestSerial);
		return;
	}

	PendingTargetServerFrame = FMath::Min(TargetServerFrame, CurrentServerFrame + PairedActionInternal::MaxTargetServerFrameLead);
	PendingTargetingRequestSerial = RequestSerial;
	PendingFrameWaitMover = LeaderMover;
	LeaderMover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::OnMoverPostFinalizeForTargeting);

	if (const UWorld* World = GetWorld())
	{
		const FTimerDelegate TimeoutDelegate = FTimerDelegate::CreateUObject(this, &ThisClass::OnTargetingSyncTimeout, RequestSerial);
		World->GetTimerManager().SetTimer(FrameWaitTimer, TimeoutDelegate, PairedActionInternal::FrameWaitTimeoutSeconds, false);
	}
}

void UGameplayAbility_PairedActionBase::OnTargetingSyncTimeout(const uint32 RequestSerial)
{
	if (!IsActive() || RequestSerial != TargetingRequestSerial)
	{
		return;
	}

	UE_LOGF(LogPairedActionBase, Warning,
		"UGameplayAbility_PairedActionBase::OnTargetingSyncTimeout falling back to immediate targeting. PendingFrame=%d",
		PendingTargetServerFrame);
	CancelPendingTargetingSync();
	ExecutePairedTargeting(RequestSerial);
}

void UGameplayAbility_PairedActionBase::CancelPendingTargetingSync()
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(TargetDataWaitTimer);
		World->GetTimerManager().ClearTimer(FrameWaitTimer);
	}

	if (UAbilitySystemComponent* ASC = PendingTargetDataASC.Get();
		IsValid(ASC) && PendingTargetDataDelegateHandle.IsValid())
	{
		ASC->AbilityTargetDataSetDelegate(PendingTargetDataSpecHandle, PendingTargetDataPredictionKey).Remove(PendingTargetDataDelegateHandle);
	}
	PendingTargetDataDelegateHandle.Reset();
	PendingTargetDataASC.Reset();
	PendingTargetDataSpecHandle = FGameplayAbilitySpecHandle();
	PendingTargetDataPredictionKey = FPredictionKey();

	if (UMoverComponent* Mover = PendingFrameWaitMover.Get())
	{
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::OnMoverPostFinalizeForTargeting);
	}
	PendingFrameWaitMover.Reset();
	PendingTargetServerFrame = INDEX_NONE;
	PendingTargetingRequestSerial = 0;
}

void UGameplayAbility_PairedActionBase::ExecutePairedTargeting(const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	APawn* Leader = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Leader) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Leader);
	if (!Targeting)
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
		return;
	}

	FTargetingSourceContext SourceContext;
	SourceContext.SourceActor = Leader;
	SourceContext.SourceObject = SceneAsset;
	const FTargetingRequestHandle RequestHandle = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);

	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(
		RequestHandle,
		FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_PairedActionBase::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	APawn* Leader = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext* SourceContext = FTargetingSourceContext::Find(RequestHandle);
	const bool bMatchesAvatar = IsValid(Leader) && SourceContext && SourceContext->SourceActor == Leader;

	APawn* SelectedFollower = nullptr;
	if (const UTargetingSubsystem* Targeting = bMatchesAvatar ? UTargetingSubsystem::GetTargetingSubsystem(Leader) : nullptr)
	{
		TArray<AActor*> Targets;
		Targeting->GetTargetingResultsActors(RequestHandle, Targets);
		if (!Targets.IsEmpty())
		{
			SelectedFollower = Cast<APawn>(Targets[0]);
		}
	}

	if (IsValid(SelectedFollower))
	{
		if (!HasAuthority(&ActivationInfo))
		{
			return;
		}

		if (bEndOnInputRelease && bInputReleasedEarly)
		{
			UE_LOGF(LogPairedActionBase, Log,
				"UGameplayAbility_PairedActionBase::OnTargetingCompleted skipped start because input was already released.");
		}
		else if (CommitAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo)
			&& TryStartPairedSession(*Leader, *SelectedFollower))
		{
			return;
		}
	}
	else if (HasAuthority(&ActivationInfo))
	{
		UE_LOGF(LogPairedActionBase, Log,
			"UGameplayAbility_PairedActionBase::OnTargetingCompleted no valid target found. Class=%ls Leader=%ls",
			*GetClass()->GetName(),
			*GetNameSafe(Leader));
	}

	if (IsActive() && TargetingRequestSerial == RequestSerial)
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
	}
}

bool UGameplayAbility_PairedActionBase::TryStartPairedSession(APawn& Leader, APawn& Follower)
{
	UWorld* World = Leader.GetWorld();
	if (!Leader.HasAuthority() || !World || !IsValid(SceneAsset))
	{
		return false;
	}

	if (PairedActionInternal::IsPairedPawnDeadOrDying(Leader) || PairedActionInternal::IsPairedPawnDeadOrDying(Follower)
		|| PairedActionInternal::IsPawnInPairedMovement(Leader) || PairedActionInternal::IsPawnInPairedMovement(Follower))
	{
		UE_LOGF(LogPairedActionBase, Warning,
			"UGameplayAbility_PairedActionBase::TryStartPairedSession rejected invalid/busy participants. Leader=%ls Follower=%ls",
			*GetNameSafe(&Leader),
			*GetNameSafe(&Follower));
		return false;
	}

	UMoverComponent* LeaderMover = Leader.FindComponentByClass<UMoverComponent>();
	UMoverComponent* FollowerMover = Follower.FindComponentByClass<UMoverComponent>();
	UPairedSceneActorComponent* LeaderSceneComp = Leader.FindComponentByClass<UPairedSceneActorComponent>();
	UPairedSceneActorComponent* FollowerSceneComp = Follower.FindComponentByClass<UPairedSceneActorComponent>();
	if (!IsValid(LeaderMover) || !IsValid(FollowerMover) || !IsValid(LeaderSceneComp) || !IsValid(FollowerSceneComp) || LeaderSceneComp == FollowerSceneComp)
	{
		UE_LOGF(LogPairedActionBase, Warning,
			"UGameplayAbility_PairedActionBase::TryStartPairedSession missing required Mover/PairedSceneActorComponent. Leader=%ls Follower=%ls",
			*GetNameSafe(&Leader),
			*GetNameSafe(&Follower));
		return false;
	}

	FContextualAnimSceneBindings SceneBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
			SceneAsset,
			FContextualAnimSceneBindingContext(&Leader),
			FContextualAnimSceneBindingContext(&Follower),
			SceneBindings)
		|| !SceneBindings.IsValid() || SceneBindings.Num() != 2)
	{
		UE_LOGF(LogPairedActionBase, Warning,
			"UGameplayAbility_PairedActionBase::TryStartPairedSession failed to create CAS bindings. SceneAsset=%ls",
			*GetNameSafe(SceneAsset));
		return false;
	}

	FPairedMovementMotionParams EffectiveParams;
	if (!BuildSessionMotionParams(Leader, Follower, EffectiveParams))
	{
		return false;
	}

	if (bUseSceneDuration)
	{
		const float DerivedSceneDuration = UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(SceneAsset);
		if (DerivedSceneDuration > 0.05f)
		{
			EffectiveParams.MaxDurationSeconds = DerivedSceneDuration;
		}
	}

	if (bUseSceneAuthoredRelativeOffset)
	{
		FVector DerivedOffset = FVector::ZeroVector;
		float DerivedRelativeYaw = 0.0f;
		if (UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(*SceneAsset, Leader, Follower, DerivedOffset, DerivedRelativeYaw))
		{
			EffectiveParams.FollowerRelativeOffset = DerivedOffset;
			EffectiveParams.FollowerRelativeYawDegrees = DerivedRelativeYaw;
		}
		else
		{
			UE_LOGF(LogPairedActionBase, Warning,
				"UGameplayAbility_PairedActionBase::TryStartPairedSession failed to derive relative offset from CAS; using configured defaults.");
		}
	}

	EffectiveParams.FollowerMaxTrackingSpeed = FMath::Max(
		EffectiveParams.FollowerMaxTrackingSpeed,
		PairedMovementMath::ResolveMaxPossibleSpeed(EffectiveParams) * 1.6f);

	FPairedSceneSessionConfig SessionConfig;
	BuildSceneSessionConfig(Leader, Follower, EffectiveParams, SessionConfig);

	const uint64 SessionId = UE::PairedMovement::AllocateSessionId();
	int32 SyncFrame = INDEX_NONE;
	double StepMs = 0.0;
	UE::PairedMovement::ComputeSynchronizedStartFrame(World, &Leader, &Follower, SyncFrame, StepMs);

	const bool bStationaryLeader = ShouldStartWithStationaryLeader();
	const FVector InitialForward = GetPawnHorizontalForward(Leader);
	FVector InitialVelocity = FVector::ZeroVector;
	if (!bStationaryLeader)
	{
		float InitialGroundMinSpeed = 0.0f;
		float UnusedMaxSpeed = 0.0f;
		float UnusedAccel = 0.0f;
		PairedMovementMath::ResolveSpeedProfile(EPairedWallState::None, EffectiveParams, InitialGroundMinSpeed, UnusedMaxSpeed, UnusedAccel);
		InitialVelocity = InitialForward * static_cast<double>(InitialGroundMinSpeed);
	}

	FVector UnusedLeaderEnd = FVector::ZeroVector;
	FVector InitialAnchorLocation = FVector::ZeroVector;
	float InitialFollowerYaw = 0.0f;
	PairedMovementMath::ComputeFollowerAnchor(
		Leader.GetActorLocation(),
		InitialVelocity,
		InitialForward,
		/*bLeaderAlreadyTickedThisFrame=*/true,
		EPairedWallState::None,
		EffectiveParams,
		/*DeltaSeconds=*/0.0f,
		UnusedLeaderEnd,
		InitialAnchorLocation,
		InitialFollowerYaw,
		bStationaryLeader);

	FPairedMovementMotionParams SimParams = EffectiveParams;
	SimParams.MaxDurationSeconds = FMath::Max(0.1f, EffectiveParams.MaxDurationSeconds);
	const FName WallModeName = ResolveLeaderWallModeName();

	FPairedMovementControlEffect LeaderEffect;
	LeaderEffect.SessionId = SessionId;
	LeaderEffect.Role = EPairedMovementRole::Leader;
	LeaderEffect.bLeaderStationary = bStationaryLeader;
	LeaderEffect.GroundModeName = LeaderGroundModeName;
	LeaderEffect.AirModeName = LeaderAirModeName;
	LeaderEffect.WallModeName = WallModeName;
	LeaderEffect.ExitModeName = ExitModeName;
	LeaderEffect.InitialDirection = InitialForward;
	LeaderEffect.Params = SimParams;

	FPairedMovementControlEffect FollowerEffect;
	FollowerEffect.SessionId = SessionId;
	FollowerEffect.Role = EPairedMovementRole::Follower;
	FollowerEffect.bLeaderStationary = bStationaryLeader;
	FollowerEffect.GroundModeName = FollowerModeName;
	FollowerEffect.AirModeName = FollowerModeName;
	FollowerEffect.WallModeName = FollowerModeName;
	FollowerEffect.ExitModeName = ExitModeName;
	FollowerEffect.InitialDirection = InitialForward;
	FollowerEffect.InitialAnchorLocation = InitialAnchorLocation;
	FollowerEffect.InitialAnchorVelocity = InitialVelocity;
	FollowerEffect.InitialFacingYaw = InitialFollowerYaw;
	FollowerEffect.Params = SimParams;

	const bool bLeaderSubmitted = UE::PairedMovement::SubmitControlEffect(*LeaderMover, LeaderEffect, SyncFrame);
	const bool bFollowerSubmitted = UE::PairedMovement::SubmitControlEffect(*FollowerMover, FollowerEffect, SyncFrame);
	if (!bLeaderSubmitted || !bFollowerSubmitted)
	{
		UE_LOGF(LogPairedActionBase, Warning,
			"UGameplayAbility_PairedActionBase::TryStartPairedSession failed to submit control effects. Leader=%d Follower=%d",
			bLeaderSubmitted ? 1 : 0,
			bFollowerSubmitted ? 1 : 0);
		FPairedMovementControlEffect RollbackEnd;
		RollbackEnd.SessionId = SessionId;
		RollbackEnd.bEndSession = true;
		UE::PairedMovement::SubmitControlEffect(*LeaderMover, RollbackEnd);
		UE::PairedMovement::SubmitControlEffect(*FollowerMover, RollbackEnd);
		return false;
	}

	if (!LeaderSceneComp->StartPairedContextualAnimScene(SceneBindings, SessionId, SessionConfig))
	{
		FPairedMovementControlEffect RollbackEnd;
		RollbackEnd.SessionId = SessionId;
		RollbackEnd.bEndSession = true;
		UE::PairedMovement::SubmitControlEffect(*LeaderMover, RollbackEnd);
		UE::PairedMovement::SubmitControlEffect(*FollowerMover, RollbackEnd);
		return false;
	}

	ActiveSessionId = SessionId;
	bSessionRunning = true;
	bObservedLeaderMoverActive = false;
	bGracefulStopPending = false;
	bEndEffectSubmitted = false;
	PendingStopServerFrame = INDEX_NONE;
	PendingStopReason.Reset();
	ActiveLeaderPawn = &Leader;
	ActiveFollowerPawn = &Follower;
	ActiveLeaderMover = LeaderMover;
	ActiveFollowerMover = FollowerMover;
	ActiveLeaderSceneComp = LeaderSceneComp;
	ActiveFollowerSceneComp = FollowerSceneComp;

	LeaderMover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::OnActiveLeaderMoverPostFinalize);
	LeaderSceneComp->OnLeftSceneDelegate.AddUniqueDynamic(this, &ThisClass::OnLeaderLeftScene);
	Leader.OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnParticipantEndPlay);
	Follower.OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnParticipantEndPlay);

	if (UYanHealthComponent* LeaderHealth = UYanHealthComponent::FindHealthComponent(&Leader))
	{
		BoundLeaderHealth = LeaderHealth;
		LeaderHealth->OnDeathStarted.AddUniqueDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	if (UYanHealthComponent* FollowerHealth = UYanHealthComponent::FindHealthComponent(&Follower))
	{
		BoundFollowerHealth = FollowerHealth;
		FollowerHealth->OnDeathStarted.AddUniqueDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}

	OnPairedSessionStarted(Leader, Follower, EffectiveParams);

	const float MaxDuration = SimParams.MaxDurationSeconds;
	const float ExtraDuration = FMath::Max(0.0f, ComputeWatchdogExtraSessionDuration(EffectiveParams));
	const float WatchdogDuration = MaxDuration + ExtraDuration + PairedActionInternal::WatchdogExtraSeconds;
	World->GetTimerManager().SetTimer(MaxDurationTimer, this, &ThisClass::OnMaxDurationExpired, WatchdogDuration, false);

	UE_LOGF(LogPairedActionBase, Log,
		"UGameplayAbility_PairedActionBase::TryStartPairedSession started. Class=%ls SessionId=%llu Leader=%ls Follower=%ls SyncFrame=%d Stationary=%d Offset=(%.1f,%.1f,%.1f) RelYaw=%.1f MaxDur=%.2f ActiveShot=%ls",
		*GetClass()->GetName(),
		SessionId,
		*GetNameSafe(&Leader),
		*GetNameSafe(&Follower),
		SyncFrame,
		bStationaryLeader ? 1 : 0,
		EffectiveParams.FollowerRelativeOffset.X,
		EffectiveParams.FollowerRelativeOffset.Y,
		EffectiveParams.FollowerRelativeOffset.Z,
		EffectiveParams.FollowerRelativeYawDegrees,
		MaxDuration,
		*SessionConfig.ActiveCameraShot.ShotTag.ToString());

	return true;
}

void UGameplayAbility_PairedActionBase::MarkCustomGracefulStopPending(
	const int32 ExpectedEndServerFrame,
	const TCHAR* Reason,
	const float FallbackTimeoutSeconds,
	const bool bInEndEffectAlreadySubmitted)
{
	bGracefulStopPending = true;
	bEndEffectSubmitted = bInEndEffectAlreadySubmitted;
	PendingStopServerFrame = ExpectedEndServerFrame;
	PendingStopReason = Reason ? Reason : TEXT("CustomGracefulStop");

	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(
			GracefulStopFallbackTimer,
			this,
			&ThisClass::OnGracefulStopFallbackTimeout,
			FMath::Max(0.1f, FallbackTimeoutSeconds),
			false);
	}
}

void UGameplayAbility_PairedActionBase::RequestGracefulSessionStop(const TCHAR* Reason)
{
	if (!bSessionRunning || ActiveSessionId == 0 || bGracefulStopPending)
	{
		return;
	}

	UWorld* World = GetWorld();
	APawn* Leader = ActiveLeaderPawn.Get();
	APawn* Follower = ActiveFollowerPawn.Get();
	UMoverComponent* LeaderMover = ActiveLeaderMover.Get();
	UMoverComponent* FollowerMover = ActiveFollowerMover.Get();
	if (!World || !IsValid(Leader) || !IsValid(LeaderMover))
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		StopActivePairedSession(Reason, /*bCompletedNaturally=*/true);
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
		return;
	}

	int32 EndServerFrame = INDEX_NONE;
	double StepMs = 0.0;
	UE::PairedMovement::ComputeSynchronizedStartFrame(World, Leader, Follower, EndServerFrame, StepMs);

	FPairedMovementControlEffect EndEffect;
	EndEffect.SessionId = ActiveSessionId;
	EndEffect.bEndSession = true;

	const bool bLeaderSubmitted = UE::PairedMovement::SubmitControlEffect(*LeaderMover, EndEffect, EndServerFrame);
	const bool bFollowerSubmitted = IsValid(FollowerMover)
		? UE::PairedMovement::SubmitControlEffect(*FollowerMover, EndEffect, EndServerFrame)
		: true;

	const int32 CurrentFrame = LeaderMover->GetLastTimeStep().ServerFrame;
	const float EstimatedDelaySeconds = (EndServerFrame != INDEX_NONE && CurrentFrame != INDEX_NONE && StepMs > 0.0)
		? FMath::Max(0.0f, static_cast<float>(EndServerFrame - CurrentFrame) * static_cast<float>(StepMs * 0.001))
		: 0.35f;

	MarkCustomGracefulStopPending(
		EndServerFrame,
		Reason ? Reason : TEXT("GracefulStop"),
		EstimatedDelaySeconds + PairedActionInternal::GracefulStopFallbackExtraSeconds,
		/*bInEndEffectAlreadySubmitted=*/true);

	UE_LOGF(LogPairedActionBase, Log,
		"UGameplayAbility_PairedActionBase::RequestGracefulSessionStop scheduled. SessionId=%llu Reason=%ls CurrentFrame=%d EndFrame=%d LeaderSub=%d FollowerSub=%d EstDelay=%.3fs",
		ActiveSessionId,
		*PendingStopReason,
		CurrentFrame,
		EndServerFrame,
		bLeaderSubmitted ? 1 : 0,
		bFollowerSubmitted ? 1 : 0,
		EstimatedDelaySeconds);
}

void UGameplayAbility_PairedActionBase::OnGracefulStopFallbackTimeout()
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedActionBase, Warning,
		"UGameplayAbility_PairedActionBase::OnGracefulStopFallbackTimeout forcing stop. SessionId=%llu Reason=%ls",
		ActiveSessionId,
		*PendingStopReason);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(PendingStopReason.IsEmpty() ? TEXT("GracefulStopFallback") : *PendingStopReason, /*bCompletedNaturally=*/true);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
}

void UGameplayAbility_PairedActionBase::OnActiveLeaderMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
{
	if (!IsActive() || !bSessionRunning || ActiveSessionId == 0)
	{
		return;
	}

	const UMoverComponent* LeaderMover = ActiveLeaderMover.Get();
	if (!IsValid(LeaderMover))
	{
		return;
	}

	const FMoverTimeStep& LastTimeStep = LeaderMover->GetLastTimeStep();
	const int32 CurrentFrame = LastTimeStep.ServerFrame;
	const FPairedMovementSyncState* PairedState = SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const bool bMoverStillActive = (PairedState != nullptr
		&& PairedState->SessionId == ActiveSessionId
		&& PairedState->IsActive(LastTimeStep));

	if (bMoverStillActive)
	{
		bObservedLeaderMoverActive = true;
		OnPairedLeaderMoverActiveFrame(SyncState, *PairedState);
		return;
	}

	const bool bConfirmedLocalExit = (PairedState != nullptr && PairedState->LastEndedSessionId == ActiveSessionId);
	const bool bReachedScheduledStop = bGracefulStopPending
		&& (bObservedLeaderMoverActive || bConfirmedLocalExit || (PendingStopServerFrame != INDEX_NONE && CurrentFrame >= PendingStopServerFrame));
	const bool bNaturalExit = !bGracefulStopPending && (bObservedLeaderMoverActive || bConfirmedLocalExit);

	if (!bReachedScheduledStop && !bNaturalExit)
	{
		return;
	}

	const FMoverDefaultSyncState* DefaultSync = SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FVector Vel = DefaultSync ? DefaultSync->GetVelocity_WorldSpace() : FVector::ZeroVector;
	const FString FinalReason = bReachedScheduledStop
		? (PendingStopReason.IsEmpty() ? TEXT("GracefulStopCompleted") : PendingStopReason)
		: TEXT("MaxDurationDeterministicExit");

	UE_LOGF(LogPairedActionBase, Log,
		"UGameplayAbility_PairedActionBase::OnActiveLeaderMoverPostFinalize finalizing stop. Class=%ls SessionId=%llu Reason=%ls Frame=%d PendingEndFrame=%d Mode=%ls Speed2D=%.1f",
		*GetClass()->GetName(),
		ActiveSessionId,
		*FinalReason,
		CurrentFrame,
		PendingStopServerFrame,
		*SyncState.MovementMode.ToString(),
		Vel.Size2D());

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(*FinalReason, /*bCompletedNaturally=*/true);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
}

void UGameplayAbility_PairedActionBase::OnMaxDurationExpired()
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedActionBase, Warning,
		"UGameplayAbility_PairedActionBase::OnMaxDurationExpired watchdog ending session. SessionId=%llu",
		ActiveSessionId);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(TEXT("MaxDurationWatchdog"), /*bCompletedNaturally=*/true);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
}

void UGameplayAbility_PairedActionBase::StopActivePairedSession(const TCHAR* Reason, const bool bCompletedNaturally)
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(MaxDurationTimer);
		World->GetTimerManager().ClearTimer(GracefulStopFallbackTimer);
	}

	if (!bSessionRunning && ActiveSessionId == 0)
	{
		return;
	}

	const uint64 StoppingSessionId = ActiveSessionId;
	const bool bAlreadySubmittedGracefulEnd = bEndEffectSubmitted;
	APawn* LeaderPawn = ActiveLeaderPawn.Get();
	APawn* FollowerPawn = ActiveFollowerPawn.Get();
	UMoverComponent* LeaderMover = ActiveLeaderMover.Get();
	UMoverComponent* FollowerMover = ActiveFollowerMover.Get();
	UPairedSceneActorComponent* LeaderSceneComp = ActiveLeaderSceneComp.Get();
	UPairedSceneActorComponent* FollowerSceneComp = ActiveFollowerSceneComp.Get();

	UnbindActiveSessionListeners();

	bSessionRunning = false;
	bObservedLeaderMoverActive = false;
	bGracefulStopPending = false;
	bEndEffectSubmitted = false;
	PendingStopServerFrame = INDEX_NONE;
	PendingStopReason.Reset();
	ActiveSessionId = 0;
	ActiveLeaderPawn.Reset();
	ActiveFollowerPawn.Reset();
	ActiveLeaderMover.Reset();
	ActiveFollowerMover.Reset();
	ActiveLeaderSceneComp.Reset();
	ActiveFollowerSceneComp.Reset();

	if (StoppingSessionId != 0)
	{
		const auto IsMoverStillInStoppingSession = [StoppingSessionId](const UMoverComponent* Mover) -> bool
		{
			if (!IsValid(Mover))
			{
				return false;
			}
			const FMoverTimeStep& LastTimeStep = Mover->GetLastTimeStep();
			const FPairedMovementSyncState* Sync = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			return Sync != nullptr && Sync->SessionId == StoppingSessionId && Sync->IsActive(LastTimeStep);
		};

		const bool bNeedLeaderEnd = !bAlreadySubmittedGracefulEnd && IsMoverStillInStoppingSession(LeaderMover);
		const bool bNeedFollowerEnd = !bAlreadySubmittedGracefulEnd && IsMoverStillInStoppingSession(FollowerMover);

		if (bNeedLeaderEnd || bNeedFollowerEnd)
		{
			int32 SyncEndFrame = INDEX_NONE;
			double StepMs = 0.0;
			if (UWorld* World = GetWorld(); World && IsValid(LeaderPawn))
			{
				UE::PairedMovement::ComputeSynchronizedStartFrame(World, LeaderPawn, FollowerPawn, SyncEndFrame, StepMs);
			}

			FPairedMovementControlEffect EndEffect;
			EndEffect.SessionId = StoppingSessionId;
			EndEffect.bEndSession = true;
			if (bNeedLeaderEnd && IsValid(LeaderMover))
			{
				UE::PairedMovement::SubmitControlEffect(*LeaderMover, EndEffect, SyncEndFrame);
			}
			if (bNeedFollowerEnd && IsValid(FollowerMover))
			{
				UE::PairedMovement::SubmitControlEffect(*FollowerMover, EndEffect, SyncEndFrame);
			}
		}
	}

	if (IsValid(LeaderSceneComp))
	{
		LeaderSceneComp->PopPairedCameraShot();
		if (LeaderSceneComp->IsInActiveScene())
		{
			LeaderSceneComp->StopPairedContextualAnimScene();
		}
	}
	if (IsValid(FollowerSceneComp))
	{
		FollowerSceneComp->PopPairedCameraShot();
		if (FollowerSceneComp->IsInActiveScene())
		{
			FollowerSceneComp->StopPairedContextualAnimScene();
		}
	}

	OnPairedSessionStopping(LeaderPawn, FollowerPawn, bCompletedNaturally, Reason);

	UE_LOGF(LogPairedActionBase, Log,
		"UGameplayAbility_PairedActionBase::StopActivePairedSession finished. Class=%ls SessionId=%llu Natural=%d Reason=%ls",
		*GetClass()->GetName(),
		StoppingSessionId,
		bCompletedNaturally ? 1 : 0,
		Reason ? Reason : TEXT("Unknown"));
}

void UGameplayAbility_PairedActionBase::UnbindActiveSessionListeners()
{
	if (UMoverComponent* LeaderMover = ActiveLeaderMover.Get())
	{
		LeaderMover->OnPostFinalize.RemoveDynamic(this, &ThisClass::OnActiveLeaderMoverPostFinalize);
	}
	if (UPairedSceneActorComponent* LeaderSceneComp = ActiveLeaderSceneComp.Get())
	{
		LeaderSceneComp->OnLeftSceneDelegate.RemoveDynamic(this, &ThisClass::OnLeaderLeftScene);
	}
	if (APawn* Leader = ActiveLeaderPawn.Get())
	{
		Leader->OnEndPlay.RemoveDynamic(this, &ThisClass::OnParticipantEndPlay);
	}
	if (APawn* Follower = ActiveFollowerPawn.Get())
	{
		Follower->OnEndPlay.RemoveDynamic(this, &ThisClass::OnParticipantEndPlay);
	}
	if (UYanHealthComponent* LeaderHealth = BoundLeaderHealth.Get())
	{
		LeaderHealth->OnDeathStarted.RemoveDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	if (UYanHealthComponent* FollowerHealth = BoundFollowerHealth.Get())
	{
		FollowerHealth->OnDeathStarted.RemoveDynamic(this, &ThisClass::OnParticipantDeathStarted);
	}
	BoundLeaderHealth.Reset();
	BoundFollowerHealth.Reset();
}
