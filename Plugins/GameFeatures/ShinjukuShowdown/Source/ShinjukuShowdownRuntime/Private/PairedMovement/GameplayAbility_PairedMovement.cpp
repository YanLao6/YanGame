#include "PairedMovement/GameplayAbility_PairedMovement.h"

#include "Abilities/Tasks/AbilityTask_WaitInputRelease.h"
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

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_PairedMovement)

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementAbility, Log, All);

namespace PairedMovementAbilityInternal
{
	constexpr int32 PairedMaxTargetServerFrameLead         = 12;
	constexpr float PairedTargetDataWaitTimeoutSeconds     = 0.2f;
	constexpr float PairedFrameWaitTimeoutSeconds          = 0.25f;
	constexpr float PairedWatchdogExtraSeconds             = 0.8f;
	constexpr float PairedGracefulStopFallbackExtraSeconds = 0.45f;

	FVector GetPairedPawnHorizontalForward(const APawn& Pawn)
	{
		// 本地控制端直接读 ControlRotation，远端客户端在服务端上则读 Mover 输入包同步上来的 ControlRotation。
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
	using namespace PairedMovementAbilityInternal;

	if (!IsValid(Leader) || !IsValid(Candidate) || Leader == Candidate)
	{
		return true;
	}

	if (IsPairedPawnDeadOrDying(*Leader) || IsPairedPawnDeadOrDying(*Candidate))
	{
		return true;
	}

	if (bPlayersOnly && !Candidate->IsPlayerControlled() && (Leader->HasAuthority() || Candidate->GetPlayerState() == nullptr))
	{
		return true;
	}

	if (IsPawnInPairedMovement(*Candidate))
	{
		return true;
	}

	const bool  bUseServerLeeway   = Leader->HasAuthority() && Leader->IsPlayerControlled() && !Leader->IsLocallyControlled();
	const float EffectiveRange     = bUseServerLeeway ? RemoteAuthorityRangeCm : RangeCm;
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
		const FVector AimForward    = GetPairedPawnHorizontalForward(*Leader);
		const double  MinForwardDot = FMath::Cos(FMath::DegreesToRadians(static_cast<double>(EffectiveHalfAngle)));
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
	const FTargetingSourceContext* Context   = FTargetingSourceContext::Find(TargetingHandle);
	const APawn*                   Leader    = Context ? Cast<APawn>(Context->SourceActor.Get()) : nullptr;
	const APawn*                   Candidate = Cast<APawn>(TargetData.HitResult.GetActor());
	return ShouldFilterCandidate(Leader, Candidate);
}

UGameplayAbility_PairedMovement::UGameplayAbility_PairedMovement(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy         = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy       = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	ActivationPolicy         = EModularAbilityActivationPolicy::OnInputTriggered;
	bAutoCommitCooldownOnEnd = false;

	SetAssetTags(FGameplayTagContainer(PairedMovementTags::Ability_ShinjukuShowdown_PairedMovement));
	WallFinishCameraShotTag = PairedMovementTags::Camera_Shot_ShinjukuShowdown_PairedMovement_WallFinish;
}

UContextualAnimSceneAsset* UGameplayAbility_PairedMovement::ResolveSceneAssetForWallState(const EPairedWallState WallState) const
{
	return UPairedSceneActorComponent::ResolvePairedSceneAssetForWallState(
		WallState, SceneAsset, LeftWallSceneAsset, RightWallSceneAsset);
}

UContextualAnimSceneAsset* UGameplayAbility_PairedMovement::ResolveSceneAssetForState(
	const EPairedWallState WallState,
	const EPairedMovementPhase Phase) const
{
	return UPairedSceneActorComponent::ResolvePairedSceneAssetForState(
		WallState, Phase, SceneAsset, LeftWallSceneAsset, RightWallSceneAsset, LeftWallFinishSceneAsset, RightWallFinishSceneAsset);
}

bool UGameplayAbility_PairedMovement::CanActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayTagContainer*     SourceTags,
	const FGameplayTagContainer*     TargetTags,
	FGameplayTagContainer*           OptionalRelevantTags) const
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

	if (PairedMovementAbilityInternal::IsPairedPawnDeadOrDying(*Leader) || PairedMovementAbilityInternal::IsPawnInPairedMovement(*Leader))
	{
		return false;
	}

	const UMoverComponent*            MoverComp = Leader->FindComponentByClass<UMoverComponent>();
	const UPairedSceneActorComponent* SceneComp = Leader->FindComponentByClass<UPairedSceneActorComponent>();
	if (!IsValid(MoverComp) || !IsValid(SceneComp))
	{
		return false;
	}

	return true;
}

void UGameplayAbility_PairedMovement::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	const uint32 RequestSerial = ++TargetingRequestSerial;
	bInputReleasedEarly        = false;
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingTargetingSync();
		StopActivePairedSession(TEXT("Reactivated"));
	}

	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	APawn* Leader = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Leader) || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		UE_LOGF(LogPairedMovementAbility,
		        Warning,
		        "UGameplayAbility_PairedMovement::ActivateAbility aborted: missing Leader, SceneAsset or TargetingPreset.");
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
			const UMoverComponent*               LeaderMover    = Leader->FindComponentByClass<UMoverComponent>();
			FPairedMovementActivationTargetData* ActivationData = new FPairedMovementActivationTargetData();
			ActivationData->TargetServerFrame                   = (IsValid(LeaderMover) && LeaderMover->IsBackendAsync())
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

	PendingTargetDataASC            = ASC;
	PendingTargetDataSpecHandle     = Handle;
	PendingTargetDataPredictionKey  = ActivationInfo.GetActivationPredictionKey();
	PendingTargetingRequestSerial   = RequestSerial;
	PendingTargetDataDelegateHandle = ASC->AbilityTargetDataSetDelegate(Handle, PendingTargetDataPredictionKey)
	                                      .AddUObject(this, &ThisClass::OnActivationTargetDataSet, RequestSerial);

	if (const UWorld* World = GetWorld())
	{
		const FTimerDelegate TimeoutDelegate = FTimerDelegate::CreateUObject(this, &ThisClass::OnTargetingSyncTimeout, RequestSerial);
		World->GetTimerManager().SetTimer(TargetDataWaitTimer, TimeoutDelegate, PairedMovementAbilityInternal::PairedTargetDataWaitTimeoutSeconds, false);
	}

	ASC->CallReplicatedTargetDataDelegatesIfSet(Handle, PendingTargetDataPredictionKey);
}

void UGameplayAbility_PairedMovement::EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const bool bReplicateEndAbility, const bool bWasCancelled)
{
	if (HasAuthority(&ActivationInfo))
	{
		CancelPendingTargetingSync();
		StopActivePairedSession(bWasCancelled ? TEXT("AbilityCancelled") : TEXT("AbilityEnded"));
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}

void UGameplayAbility_PairedMovement::OnInputReleased(const float TimeHeld)
{
	if (!IsActive() || !bEndOnInputRelease)
	{
		return;
	}

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::OnInputReleased triggered. TimeHeld=%.3f SessionRunning=%d",
	        TimeHeld,
	        bSessionRunning ? 1 : 0);

	bInputReleasedEarly                                 = true;
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	if (HasAuthority(&ActivationInfo))
	{
		if (bSessionRunning)
		{
			// 贴墙 Active 态松键且已配置终结演出：先切入贴墙终结悬停 CAS + 特写镜头，播完后再由同步到期帧统一甩出 B；
			// 已处于 WallFinish 或等待终结切入时忽略重复松键，避免提前打断特写演出。
			if (const UMoverComponent* LeaderMover = ActiveLeaderMover.Get(); IsValid(LeaderMover))
			{
				const FMoverTimeStep& LastTimeStep = LeaderMover->GetLastTimeStep();
				const FPairedMovementSyncState* PairedState = LeaderMover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
				if (PairedState && PairedState->SessionId == ActiveSessionId && PairedState->IsActive(LastTimeStep))
				{
					if (PairedState->IsInWallFinish() || bWallFinishPending)
					{
						return;
					}
					if (PairedState->IsOnWall()
						&& PairedState->Params.WallParams.bEnableWallFinish
						&& PairedState->Params.WallParams.WallFinishDurationSeconds > UE_SMALL_NUMBER
						&& (IsValid(LeftWallFinishSceneAsset) || IsValid(RightWallFinishSceneAsset)))
					{
						RequestWallFinishStop(TEXT("InputReleasedOnWall"), PairedState->Params.WallParams.WallFinishDurationSeconds);
						return;
					}
				}
			}

			// 优雅同步退出：计算双端统一退出物理帧并下发 EndEffect，维持 CAS 至物理帧退出后再收尾，
			// 彻底避免 CAS 提前停止导致角色在剩余移动帧内播放行走动画或因晚到触发回滚。
			RequestGracefulSessionStop(TEXT("InputReleased"));
		}
		else if (!PendingTargetDataASC.IsValid() && !PendingFrameWaitMover.IsValid())
		{
			EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
		}
	}
}

void UGameplayAbility_PairedMovement::OnLeaderLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent)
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
		UE_LOGF(LogPairedMovementAbility,
		        Log,
		        "UGameplayAbility_PairedMovement::OnLeaderLeftScene ending session. SessionId=%llu",
		        ActiveSessionId);
		StopActivePairedSession(TEXT("LeaderLeftScene"));
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
	}
}

void UGameplayAbility_PairedMovement::OnParticipantEndPlay(AActor* Actor, const EEndPlayReason::Type Reason)
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedMovementAbility,
	        Warning,
	        "UGameplayAbility_PairedMovement::OnParticipantEndPlay aborting session. Actor=%ls SessionId=%llu",
	        *GetNameSafe(Actor),
	        ActiveSessionId);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(TEXT("ParticipantEndPlay"));
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
}

void UGameplayAbility_PairedMovement::OnParticipantDeathStarted(AActor* OwningActor)
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::OnParticipantDeathStarted aborting session. Actor=%ls SessionId=%llu",
	        *GetNameSafe(OwningActor),
	        ActiveSessionId);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(TEXT("ParticipantDeath"));
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
}

void UGameplayAbility_PairedMovement::OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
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

void UGameplayAbility_PairedMovement::OnActivationTargetDataSet(
	const FGameplayAbilityTargetDataHandle& TargetDataHandle,
	FGameplayTag                            ApplicationTag,
	const uint32                            RequestSerial)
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

	UAbilitySystemComponent*         ASC           = PendingTargetDataASC.Get();
	const FGameplayAbilitySpecHandle SpecHandle    = PendingTargetDataSpecHandle;
	const FPredictionKey             PredictionKey = PendingTargetDataPredictionKey;
	CancelPendingTargetingSync();
	if (IsValid(ASC))
	{
		ASC->ConsumeClientReplicatedTargetData(SpecHandle, PredictionKey);
	}

	const FGameplayAbilityActorInfo* ActorInfo   = GetCurrentActorInfo();
	APawn*                           Leader      = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	UMoverComponent*                 LeaderMover = IsValid(Leader) ? Leader->FindComponentByClass<UMoverComponent>() : nullptr;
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

	PendingTargetServerFrame      = FMath::Min(TargetServerFrame, CurrentServerFrame + PairedMovementAbilityInternal::PairedMaxTargetServerFrameLead);
	PendingTargetingRequestSerial = RequestSerial;
	PendingFrameWaitMover         = LeaderMover;
	LeaderMover->OnPostFinalize.AddUniqueDynamic(this, &ThisClass::OnMoverPostFinalizeForTargeting);

	if (const UWorld* World = GetWorld())
	{
		const FTimerDelegate TimeoutDelegate = FTimerDelegate::CreateUObject(this, &ThisClass::OnTargetingSyncTimeout, RequestSerial);
		World->GetTimerManager().SetTimer(FrameWaitTimer, TimeoutDelegate, PairedMovementAbilityInternal::PairedFrameWaitTimeoutSeconds, false);
	}
}

void UGameplayAbility_PairedMovement::OnTargetingSyncTimeout(const uint32 RequestSerial)
{
	if (!IsActive() || RequestSerial != TargetingRequestSerial)
	{
		return;
	}

	UE_LOGF(LogPairedMovementAbility,
	        Warning,
	        "UGameplayAbility_PairedMovement::OnTargetingSyncTimeout falling back to immediate targeting. PendingFrame=%d",
	        PendingTargetServerFrame);
	CancelPendingTargetingSync();
	ExecutePairedTargeting(RequestSerial);
}

void UGameplayAbility_PairedMovement::CancelPendingTargetingSync()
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
	PendingTargetDataSpecHandle    = FGameplayAbilitySpecHandle();
	PendingTargetDataPredictionKey = FPredictionKey();

	if (UMoverComponent* Mover = PendingFrameWaitMover.Get())
	{
		Mover->OnPostFinalize.RemoveDynamic(this, &ThisClass::OnMoverPostFinalizeForTargeting);
	}
	PendingFrameWaitMover.Reset();
	PendingTargetServerFrame      = INDEX_NONE;
	PendingTargetingRequestSerial = 0;
}

void UGameplayAbility_PairedMovement::ExecutePairedTargeting(const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo*     ActorInfo      = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	APawn*                               Leader         = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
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
	SourceContext.SourceActor                   = Leader;
	SourceContext.SourceObject                  = SceneAsset;
	const FTargetingRequestHandle RequestHandle = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);

	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(
		RequestHandle,
		FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_PairedMovement::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo*     ActorInfo      = GetCurrentActorInfo();
	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	APawn*                               Leader         = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext*       SourceContext  = FTargetingSourceContext::Find(RequestHandle);
	const bool                           bMatchesAvatar = IsValid(Leader) && SourceContext && SourceContext->SourceActor == Leader;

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
			// 客户端预测命中，保持技能激活直至服务端复制结束。
			return;
		}

		if (bEndOnInputRelease && bInputReleasedEarly)
		{
			UE_LOGF(LogPairedMovementAbility,
			        Log,
			        "UGameplayAbility_PairedMovement::OnTargetingCompleted skipped start because input was already released.");
		}
		else if (CommitAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo)
		         && TryStartPairedSession(*Leader, *SelectedFollower))
		{
			return;
		}
	}
	else if (HasAuthority(&ActivationInfo))
	{
		UE_LOGF(LogPairedMovementAbility,
		        Log,
		        "UGameplayAbility_PairedMovement::OnTargetingCompleted no valid target found. Leader=%ls",
		        *GetNameSafe(Leader));
	}

	if (IsActive() && TargetingRequestSerial == RequestSerial)
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/true);
	}
}

bool UGameplayAbility_PairedMovement::TryStartPairedSession(APawn& Leader, APawn& Follower)
{
	UWorld* World = Leader.GetWorld();
	if (!Leader.HasAuthority() || !World || !IsValid(SceneAsset))
	{
		return false;
	}

	if (PairedMovementAbilityInternal::IsPairedPawnDeadOrDying(Leader) || PairedMovementAbilityInternal::IsPairedPawnDeadOrDying(Follower)
	    || PairedMovementAbilityInternal::IsPawnInPairedMovement(Leader) || PairedMovementAbilityInternal::IsPawnInPairedMovement(Follower))
	{
		UE_LOGF(LogPairedMovementAbility,
		        Warning,
		        "UGameplayAbility_PairedMovement::TryStartPairedSession rejected invalid/busy participants. Leader=%ls Follower=%ls",
		        *GetNameSafe(&Leader),
		        *GetNameSafe(&Follower));
		return false;
	}

	UMoverComponent*            LeaderMover       = Leader.FindComponentByClass<UMoverComponent>();
	UMoverComponent*            FollowerMover     = Follower.FindComponentByClass<UMoverComponent>();
	UPairedSceneActorComponent* LeaderSceneComp   = Leader.FindComponentByClass<UPairedSceneActorComponent>();
	UPairedSceneActorComponent* FollowerSceneComp = Follower.FindComponentByClass<UPairedSceneActorComponent>();
	if (!IsValid(LeaderMover) || !IsValid(FollowerMover) || !IsValid(LeaderSceneComp) || !IsValid(FollowerSceneComp) || LeaderSceneComp == FollowerSceneComp)
	{
		UE_LOGF(LogPairedMovementAbility,
		        Warning,
		        "UGameplayAbility_PairedMovement::TryStartPairedSession missing required Mover/PairedSceneActorComponent. Leader=%ls Follower=%ls",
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
		UE_LOGF(LogPairedMovementAbility,
		        Warning,
		        "UGameplayAbility_PairedMovement::TryStartPairedSession failed to create CAS bindings. SceneAsset=%ls",
		        *GetNameSafe(SceneAsset));
		return false;
	}

	FPairedMovementMotionParams EffectiveParams = MotionParams;
	EffectiveParams.FollowerMaxTrackingSpeed    = FMath::Max(EffectiveParams.FollowerMaxTrackingSpeed, PairedMovementMath::ResolveMaxPossibleSpeed(EffectiveParams) * 1.6f);

	const bool bHasAnyWallFinishScene = IsValid(LeftWallFinishSceneAsset) || IsValid(RightWallFinishSceneAsset);
	if (!bHasAnyWallFinishScene)
	{
		EffectiveParams.WallParams.bEnableWallFinish = false;
	}
	else if (EffectiveParams.WallParams.bEnableWallFinish && bUseWallFinishSceneDuration)
	{
		const float RightDur = UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(RightWallFinishSceneAsset);
		const float LeftDur  = UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(LeftWallFinishSceneAsset);
		const float DerivedDuration = FMath::Max(RightDur, LeftDur);
		if (DerivedDuration > 0.05f)
		{
			EffectiveParams.WallParams.WallFinishDurationSeconds = DerivedDuration;
		}
	}

	if (bUseSceneAuthoredRelativeOffset)
	{
		FVector DerivedOffset      = FVector::ZeroVector;
		float   DerivedRelativeYaw = 0.0f;
		if (UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(*SceneAsset, Leader, Follower, DerivedOffset, DerivedRelativeYaw))
		{
			EffectiveParams.FollowerRelativeOffset     = DerivedOffset;
			EffectiveParams.FollowerRelativeYawDegrees = DerivedRelativeYaw;
		}
		else
		{
			UE_LOGF(LogPairedMovementAbility,
			        Warning,
			        "UGameplayAbility_PairedMovement::TryStartPairedSession failed to derive relative offset from CAS; using configured defaults.");
		}

		if (IsValid(LeftWallSceneAsset))
		{
			FVector LeftDerivedOffset = FVector::ZeroVector;
			float   LeftDerivedYaw    = 0.0f;
			if (UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(*LeftWallSceneAsset, Leader, Follower, LeftDerivedOffset, LeftDerivedYaw))
			{
				EffectiveParams.WallParams.LeftWallFollowerOffset     = LeftDerivedOffset;
				EffectiveParams.WallParams.LeftWallFollowerYawDegrees = LeftDerivedYaw;
			}
		}

		if (IsValid(RightWallSceneAsset))
		{
			FVector RightDerivedOffset = FVector::ZeroVector;
			float   RightDerivedYaw    = 0.0f;
			if (UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(*RightWallSceneAsset, Leader, Follower, RightDerivedOffset, RightDerivedYaw))
			{
				EffectiveParams.WallParams.RightWallFollowerOffset     = RightDerivedOffset;
				EffectiveParams.WallParams.RightWallFollowerYawDegrees = RightDerivedYaw;
			}
		}
	}

	const uint64 SessionId = UE::PairedMovement::AllocateSessionId();
	int32        SyncFrame = INDEX_NONE;
	double       StepMs    = 0.0;
	UE::PairedMovement::ComputeSynchronizedStartFrame(World, &Leader, &Follower, SyncFrame, StepMs);

	float InitialGroundMinSpeed = 0.0f;
	float UnusedGroundMaxSpeed  = 0.0f;
	float UnusedGroundAccel     = 0.0f;
	PairedMovementMath::ResolveSpeedProfile(EPairedWallState::None, EffectiveParams, InitialGroundMinSpeed, UnusedGroundMaxSpeed, UnusedGroundAccel);

	const FVector InitialForward  = PairedMovementAbilityInternal::GetPairedPawnHorizontalForward(Leader);
	const FVector InitialVelocity = InitialForward * static_cast<double>(InitialGroundMinSpeed);

	FVector UnusedLeaderEnd       = FVector::ZeroVector;
	FVector InitialAnchorLocation = FVector::ZeroVector;
	float   InitialFollowerYaw    = 0.0f;
	PairedMovementMath::ComputeFollowerAnchor(Leader.GetActorLocation(),
	                                          InitialVelocity,
	                                          InitialForward,
	                                          /*bLeaderAlreadyTickedThisFrame=*/
	                                          true,
	                                          EffectiveParams,
	                                          /*DeltaSeconds=*/
	                                          0.0f,
	                                          UnusedLeaderEnd,
	                                          InitialAnchorLocation,
	                                          InitialFollowerYaw);

	// 仿真层与权威端使用完全一致的 MaxDurationSeconds，使双端与服务端在自然超时时于同一确定性物理帧退出，零额外网络包零回滚。
	FPairedMovementMotionParams SimParams = EffectiveParams;
	SimParams.MaxDurationSeconds          = FMath::Max(0.1f, EffectiveParams.MaxDurationSeconds);

	FPairedMovementControlEffect LeaderEffect;
	LeaderEffect.SessionId        = SessionId;
	LeaderEffect.Role             = EPairedMovementRole::Leader;
	LeaderEffect.GroundModeName   = LeaderGroundModeName;
	LeaderEffect.AirModeName      = LeaderAirModeName;
	LeaderEffect.WallModeName     = LeaderWallModeName;
	LeaderEffect.ExitModeName     = ExitModeName;
	LeaderEffect.InitialDirection = InitialForward;
	LeaderEffect.Params           = SimParams;

	FPairedMovementControlEffect FollowerEffect;
	FollowerEffect.SessionId             = SessionId;
	FollowerEffect.Role                  = EPairedMovementRole::Follower;
	FollowerEffect.GroundModeName        = FollowerModeName;
	FollowerEffect.AirModeName           = FollowerModeName;
	FollowerEffect.WallModeName          = FollowerModeName;
	FollowerEffect.ExitModeName          = ExitModeName;
	FollowerEffect.InitialDirection      = InitialForward;
	FollowerEffect.InitialAnchorLocation = InitialAnchorLocation;
	FollowerEffect.InitialAnchorVelocity = InitialVelocity;
	FollowerEffect.InitialFacingYaw      = InitialFollowerYaw;
	FollowerEffect.Params                = SimParams;

	const bool bLeaderSubmitted   = UE::PairedMovement::SubmitControlEffect(*LeaderMover, LeaderEffect, SyncFrame);
	const bool bFollowerSubmitted = UE::PairedMovement::SubmitControlEffect(*FollowerMover, FollowerEffect, SyncFrame);
	if (!bLeaderSubmitted || !bFollowerSubmitted)
	{
		UE_LOGF(LogPairedMovementAbility,
		        Warning,
		        "UGameplayAbility_PairedMovement::TryStartPairedSession failed to submit control effects. Leader=%d Follower=%d",
		        bLeaderSubmitted ? 1 : 0,
		        bFollowerSubmitted ? 1 : 0);
		FPairedMovementControlEffect RollbackEnd;
		RollbackEnd.SessionId   = SessionId;
		RollbackEnd.bEndSession = true;
		UE::PairedMovement::SubmitControlEffect(*LeaderMover, RollbackEnd);
		UE::PairedMovement::SubmitControlEffect(*FollowerMover, RollbackEnd);
		return false;
	}

	if (!LeaderSceneComp->StartPairedContextualAnimScene(
		    SceneBindings,
		    SessionId,
		    bLoopSceneAnimation,
		    LeftWallSceneAsset,
		    RightWallSceneAsset,
		    LeftWallFinishSceneAsset,
		    RightWallFinishSceneAsset,
		    WallFinishCameraShotTag,
		    WallFinishCameraShotPriority,
		    bApplyWallFinishCameraToFollower))
	{
		FPairedMovementControlEffect RollbackEnd;
		RollbackEnd.SessionId   = SessionId;
		RollbackEnd.bEndSession = true;
		UE::PairedMovement::SubmitControlEffect(*LeaderMover, RollbackEnd);
		UE::PairedMovement::SubmitControlEffect(*FollowerMover, RollbackEnd);
		return false;
	}

	ActiveSessionId            = SessionId;
	ActiveCasWallState         = EPairedWallState::None;
	ActiveCasPhase             = EPairedMovementPhase::Active;
	ActiveSceneAsset           = SceneAsset;
	bSessionRunning            = true;
	bObservedLeaderMoverActive = false;
	bGracefulStopPending       = false;
	bEndEffectSubmitted        = false;
	bWallFinishPending         = false;
	PendingStopServerFrame     = INDEX_NONE;
	PendingStopReason.Reset();
	ActiveLeaderPawn        = &Leader;
	ActiveFollowerPawn      = &Follower;
	ActiveLeaderMover       = LeaderMover;
	ActiveFollowerMover     = FollowerMover;
	ActiveLeaderSceneComp   = LeaderSceneComp;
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

	// 自然到期由 FPairedMovementSyncState::ExpirationSimTimeMs 在物理帧确定性触发，OnActiveLeaderMoverPostFinalize 即时收尾；
	// MaxDurationTimer 仅作异常兜底看门狗，防止 Mover 停止 Tick 时会话悬挂（计入贴墙终结演出窗口时长）。
	const float MaxDuration         = FMath::Max(0.1f, EffectiveParams.MaxDurationSeconds);
	const float WallFinishExtra     = EffectiveParams.WallParams.bEnableWallFinish ? FMath::Max(0.0f, EffectiveParams.WallParams.WallFinishDurationSeconds) : 0.0f;
	const float WatchdogDuration    = MaxDuration + WallFinishExtra + PairedMovementAbilityInternal::PairedWatchdogExtraSeconds;
	World->GetTimerManager().SetTimer(MaxDurationTimer, this, &ThisClass::OnMaxDurationExpired, WatchdogDuration, false);

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::TryStartPairedSession started. SessionId=%llu Leader=%ls Follower=%ls SyncFrame=%d Offset=(%.1f,%.1f,%.1f) RelYaw=%.1f GroundSpeed=[%.1f..%.1f @%.1f] WallSpeed=[%.1f..%.1f @%.1f] Ctrl=%.2f MaxDur=%.2f WallDrag=%d LeftWallOffset=(%.1f,%.1f,%.1f) RightWallOffset=(%.1f,%.1f,%.1f)",
	        SessionId,
	        *GetNameSafe(&Leader),
	        *GetNameSafe(&Follower),
	        SyncFrame,
	        EffectiveParams.FollowerRelativeOffset.X,
	        EffectiveParams.FollowerRelativeOffset.Y,
	        EffectiveParams.FollowerRelativeOffset.Z,
	        EffectiveParams.FollowerRelativeYawDegrees,
	        EffectiveParams.GroundMinSpeed,
	        EffectiveParams.GroundMaxSpeed,
	        EffectiveParams.GroundAcceleration,
	        EffectiveParams.WallParams.WallMinSpeed,
	        EffectiveParams.WallParams.WallMaxSpeed,
	        EffectiveParams.WallParams.WallAcceleration,
	        EffectiveParams.PlayerControlRatio,
	        MaxDuration,
	        EffectiveParams.WallParams.bEnableWallDrag ? 1 : 0,
	        EffectiveParams.WallParams.LeftWallFollowerOffset.X,
	        EffectiveParams.WallParams.LeftWallFollowerOffset.Y,
	        EffectiveParams.WallParams.LeftWallFollowerOffset.Z,
	        EffectiveParams.WallParams.RightWallFollowerOffset.X,
	        EffectiveParams.WallParams.RightWallFollowerOffset.Y,
	        EffectiveParams.WallParams.RightWallFollowerOffset.Z);

	return true;
}

void UGameplayAbility_PairedMovement::TrySwitchActiveSceneForState(
	const EPairedWallState NewWallState,
	const EPairedMovementPhase NewPhase)
{
	if (!IsActive() || !bSessionRunning || ActiveSessionId == 0)
	{
		return;
	}
	if (bGracefulStopPending && NewPhase != EPairedMovementPhase::WallFinish)
	{
		return;
	}

	APawn*                      Leader          = ActiveLeaderPawn.Get();
	APawn*                      Follower        = ActiveFollowerPawn.Get();
	UPairedSceneActorComponent* LeaderSceneComp = ActiveLeaderSceneComp.Get();
	if (!IsValid(Leader) || !IsValid(Follower) || !IsValid(LeaderSceneComp) || !Leader->HasAuthority())
	{
		return;
	}

	const EPairedWallState     PrevWallState    = ActiveCasWallState;
	const EPairedMovementPhase PrevPhase        = ActiveCasPhase;
	const bool                 bIsWallFinish    = (NewPhase == EPairedMovementPhase::WallFinish);
	UContextualAnimSceneAsset* TargetSceneAsset = ResolveSceneAssetForState(NewWallState, NewPhase);
	if (!IsValid(TargetSceneAsset))
	{
		ActiveCasWallState = NewWallState;
		ActiveCasPhase     = NewPhase;
		return;
	}

	if (TargetSceneAsset == ActiveSceneAsset.Get() && NewPhase == PrevPhase)
	{
		ActiveCasWallState = NewWallState;
		return;
	}

	FContextualAnimSceneBindings NewBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    TargetSceneAsset,
		    FContextualAnimSceneBindingContext(Leader),
		    FContextualAnimSceneBindingContext(Follower),
		    NewBindings)
	    || !NewBindings.IsValid() || NewBindings.Num() != 2)
	{
		UE_LOGF(LogPairedMovementAbility,
		        Warning,
		        "UGameplayAbility_PairedMovement::TrySwitchActiveSceneForState failed to build CAS bindings. SessionId=%llu WallState=%u->%u Phase=%u->%u Asset=%ls",
		        ActiveSessionId,
		        static_cast<uint32>(PrevWallState),
		        static_cast<uint32>(NewWallState),
		        static_cast<uint32>(PrevPhase),
		        static_cast<uint32>(NewPhase),
		        *GetNameSafe(TargetSceneAsset));
		return;
	}

	if (LeaderSceneComp->SwitchPairedContextualAnimScene(NewBindings, ActiveSessionId, bIsWallFinish ? false : bLoopSceneAnimation, bIsWallFinish))
	{
		ActiveCasWallState = NewWallState;
		ActiveCasPhase     = NewPhase;
		ActiveSceneAsset   = TargetSceneAsset;
		UE_LOGF(LogPairedMovementAbility,
		        Log,
		        "UGameplayAbility_PairedMovement::TrySwitchActiveSceneForState switched CAS. SessionId=%llu WallState=%u->%u Phase=%u->%u Asset=%ls",
		        ActiveSessionId,
		        static_cast<uint32>(PrevWallState),
		        static_cast<uint32>(NewWallState),
		        static_cast<uint32>(PrevPhase),
		        static_cast<uint32>(NewPhase),
		        *GetNameSafe(TargetSceneAsset));
	}
}

void UGameplayAbility_PairedMovement::RequestWallFinishStop(const TCHAR* Reason, const float FinishDurationSeconds)
{
	if (!bSessionRunning || ActiveSessionId == 0 || bGracefulStopPending || bWallFinishPending)
	{
		return;
	}

	UWorld*          World         = GetWorld();
	APawn*           Leader        = ActiveLeaderPawn.Get();
	APawn*           Follower      = ActiveFollowerPawn.Get();
	UMoverComponent* LeaderMover   = ActiveLeaderMover.Get();
	UMoverComponent* FollowerMover = ActiveFollowerMover.Get();
	if (!World || !IsValid(Leader) || !IsValid(LeaderMover))
	{
		RequestGracefulSessionStop(Reason);
		return;
	}

	int32  FinishStartFrame = INDEX_NONE;
	double StepMs           = 0.0;
	UE::PairedMovement::ComputeSynchronizedStartFrame(World, Leader, Follower, FinishStartFrame, StepMs);

	const float SafeFinishDuration = FMath::Max(0.05f, FinishDurationSeconds);
	const double SafeStepSeconds   = (StepMs > UE_SMALL_NUMBER) ? (StepMs * 0.001) : (1.0 / 60.0);
	const int32 FinishFrames       = FMath::Max(1, FMath::CeilToInt32(static_cast<double>(SafeFinishDuration) / SafeStepSeconds));

	bGracefulStopPending   = true;
	bWallFinishPending     = true;
	PendingStopServerFrame = (FinishStartFrame != INDEX_NONE) ? (FinishStartFrame + FinishFrames) : INDEX_NONE;
	PendingStopReason      = Reason ? Reason : TEXT("WallFinishStop");

	FPairedMovementControlEffect FinishEffect;
	FinishEffect.SessionId                 = ActiveSessionId;
	FinishEffect.bEnterWallFinish          = true;
	FinishEffect.WallFinishDurationSeconds = SafeFinishDuration;

	const bool bLeaderSubmitted   = UE::PairedMovement::SubmitControlEffect(*LeaderMover, FinishEffect, FinishStartFrame);
	const bool bFollowerSubmitted = IsValid(FollowerMover)
		                                ? UE::PairedMovement::SubmitControlEffect(*FollowerMover, FinishEffect, FinishStartFrame)
		                                : true;

	const int32 CurrentFrame          = LeaderMover->GetLastTimeStep().ServerFrame;
	const float EstimatedDelaySeconds = (FinishStartFrame != INDEX_NONE && CurrentFrame != INDEX_NONE && StepMs > 0.0)
		                                    ? FMath::Max(0.0f, static_cast<float>(FinishStartFrame - CurrentFrame) * static_cast<float>(StepMs * 0.001))
		                                    : 0.35f;

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::RequestWallFinishStop scheduled. SessionId=%llu Reason=%ls CurrentFrame=%d FinishStartFrame=%d ExpectedEndFrame=%d FinishDur=%.3fs LeaderSub=%d FollowerSub=%d",
	        ActiveSessionId,
	        *PendingStopReason,
	        CurrentFrame,
	        FinishStartFrame,
	        PendingStopServerFrame,
	        SafeFinishDuration,
	        bLeaderSubmitted ? 1 : 0,
	        bFollowerSubmitted ? 1 : 0);

	World->GetTimerManager().SetTimer(GracefulStopFallbackTimer,
	                                  this,
	                                  &ThisClass::OnGracefulStopFallbackTimeout,
	                                  EstimatedDelaySeconds + SafeFinishDuration + PairedMovementAbilityInternal::PairedGracefulStopFallbackExtraSeconds,
	                                  false);
}

void UGameplayAbility_PairedMovement::RequestGracefulSessionStop(const TCHAR* Reason)
{
	if (!bSessionRunning || ActiveSessionId == 0 || bGracefulStopPending)
	{
		return;
	}

	UWorld*          World         = GetWorld();
	APawn*           Leader        = ActiveLeaderPawn.Get();
	APawn*           Follower      = ActiveFollowerPawn.Get();
	UMoverComponent* LeaderMover   = ActiveLeaderMover.Get();
	UMoverComponent* FollowerMover = ActiveFollowerMover.Get();
	if (!World || !IsValid(Leader) || !IsValid(LeaderMover))
	{
		const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
		StopActivePairedSession(Reason);
		EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
		return;
	}

	int32  EndServerFrame = INDEX_NONE;
	double StepMs         = 0.0;
	UE::PairedMovement::ComputeSynchronizedStartFrame(World, Leader, Follower, EndServerFrame, StepMs);

	bGracefulStopPending   = true;
	bEndEffectSubmitted    = true;
	PendingStopServerFrame = EndServerFrame;
	PendingStopReason      = Reason ? Reason : TEXT("GracefulStop");

	FPairedMovementControlEffect EndEffect;
	EndEffect.SessionId   = ActiveSessionId;
	EndEffect.bEndSession = true;

	const bool bLeaderSubmitted   = UE::PairedMovement::SubmitControlEffect(*LeaderMover, EndEffect, EndServerFrame);
	const bool bFollowerSubmitted = IsValid(FollowerMover)
		                                ? UE::PairedMovement::SubmitControlEffect(*FollowerMover, EndEffect, EndServerFrame)
		                                : true;

	const int32 CurrentFrame          = LeaderMover->GetLastTimeStep().ServerFrame;
	const float EstimatedDelaySeconds = (EndServerFrame != INDEX_NONE && CurrentFrame != INDEX_NONE && StepMs > 0.0)
		                                    ? FMath::Max(0.0f, static_cast<float>(EndServerFrame - CurrentFrame) * static_cast<float>(StepMs * 0.001))
		                                    : 0.35f;

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::RequestGracefulSessionStop scheduled. SessionId=%llu Reason=%ls CurrentFrame=%d EndFrame=%d LeaderSub=%d FollowerSub=%d EstDelay=%.3fs",
	        ActiveSessionId,
	        *PendingStopReason,
	        CurrentFrame,
	        EndServerFrame,
	        bLeaderSubmitted ? 1 : 0,
	        bFollowerSubmitted ? 1 : 0,
	        EstimatedDelaySeconds);

	World->GetTimerManager().SetTimer(GracefulStopFallbackTimer,
	                                  this,
	                                  &ThisClass::OnGracefulStopFallbackTimeout,
	                                  EstimatedDelaySeconds + PairedMovementAbilityInternal::PairedGracefulStopFallbackExtraSeconds,
	                                  false);
}

void UGameplayAbility_PairedMovement::OnGracefulStopFallbackTimeout()
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedMovementAbility,
	        Warning,
	        "UGameplayAbility_PairedMovement::OnGracefulStopFallbackTimeout forcing stop. SessionId=%llu Reason=%ls",
	        ActiveSessionId,
	        *PendingStopReason);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(PendingStopReason.IsEmpty() ? TEXT("GracefulStopFallback") : *PendingStopReason);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
}

void UGameplayAbility_PairedMovement::OnActiveLeaderMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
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

	const FMoverTimeStep&           LastTimeStep      = LeaderMover->GetLastTimeStep();
	const int32                     CurrentFrame      = LastTimeStep.ServerFrame;
	const FPairedMovementSyncState* PairedState       = SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const bool                      bMoverStillActive = (PairedState != nullptr
	                                                     && PairedState->SessionId == ActiveSessionId
	                                                     && PairedState->IsActive(LastTimeStep));

	if (bMoverStillActive)
	{
		bObservedLeaderMoverActive = true;
		if (PairedState->IsInWallFinish())
		{
			bWallFinishPending = false;
		}
		if (PairedState->WallState != ActiveCasWallState || PairedState->Phase != ActiveCasPhase)
		{
			TrySwitchActiveSceneForState(PairedState->WallState, PairedState->Phase);
		}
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
	const FVector                 Vel         = DefaultSync ? DefaultSync->GetVelocity_WorldSpace() : FVector::ZeroVector;
	const FString                 FinalReason = bReachedScheduledStop
		                                            ? (PendingStopReason.IsEmpty() ? TEXT("GracefulStopCompleted") : PendingStopReason)
		                                            : TEXT("MaxDurationDeterministicExit");

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::OnActiveLeaderMoverPostFinalize finalizing stop. SessionId=%llu Reason=%ls Frame=%d PendingEndFrame=%d Mode=%ls Speed2D=%.1f",
	        ActiveSessionId,
	        *FinalReason,
	        CurrentFrame,
	        PendingStopServerFrame,
	        *SyncState.MovementMode.ToString(),
	        Vel.Size2D());

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(*FinalReason);
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
}

void UGameplayAbility_PairedMovement::OnMaxDurationExpired()
{
	if (!IsActive() || !bSessionRunning)
	{
		return;
	}

	UE_LOGF(LogPairedMovementAbility,
	        Warning,
	        "UGameplayAbility_PairedMovement::OnMaxDurationExpired watchdog ending session. SessionId=%llu",
	        ActiveSessionId);

	const FGameplayAbilityActivationInfo ActivationInfo = GetCurrentActivationInfo();
	StopActivePairedSession(TEXT("MaxDurationWatchdog"));
	EndAbility(GetCurrentAbilitySpecHandle(), GetCurrentActorInfo(), ActivationInfo, HasAuthority(&ActivationInfo), /*bWasCancelled=*/false);
}

void UGameplayAbility_PairedMovement::StopActivePairedSession(const TCHAR* Reason)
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

	const uint64                StoppingSessionId            = ActiveSessionId;
	const bool                  bAlreadySubmittedGracefulEnd = bEndEffectSubmitted;
	APawn*                      LeaderPawn                   = ActiveLeaderPawn.Get();
	APawn*                      FollowerPawn                 = ActiveFollowerPawn.Get();
	UMoverComponent*            LeaderMover                  = ActiveLeaderMover.Get();
	UMoverComponent*            FollowerMover                = ActiveFollowerMover.Get();
	UPairedSceneActorComponent* LeaderSceneComp              = ActiveLeaderSceneComp.Get();
	UPairedSceneActorComponent* FollowerSceneComp            = ActiveFollowerSceneComp.Get();

	UnbindActiveSessionListeners();

	bSessionRunning            = false;
	bObservedLeaderMoverActive = false;
	bGracefulStopPending       = false;
	bEndEffectSubmitted        = false;
	bWallFinishPending         = false;
	PendingStopServerFrame     = INDEX_NONE;
	PendingStopReason.Reset();
	ActiveSessionId    = 0;
	ActiveCasWallState = EPairedWallState::None;
	ActiveCasPhase     = EPairedMovementPhase::Active;
	ActiveSceneAsset.Reset();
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
			const FMoverTimeStep&           LastTimeStep = Mover->GetLastTimeStep();
			const FPairedMovementSyncState* Sync         = Mover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			return Sync != nullptr && Sync->SessionId == StoppingSessionId && Sync->IsActive(LastTimeStep);
		};

		const bool bNeedLeaderEnd   = !bAlreadySubmittedGracefulEnd && IsMoverStillInStoppingSession(LeaderMover);
		const bool bNeedFollowerEnd = !bAlreadySubmittedGracefulEnd && IsMoverStillInStoppingSession(FollowerMover);

		if (bNeedLeaderEnd || bNeedFollowerEnd)
		{
			int32  SyncEndFrame = INDEX_NONE;
			double StepMs       = 0.0;
			if (UWorld* World = GetWorld(); World && IsValid(LeaderPawn))
			{
				UE::PairedMovement::ComputeSynchronizedStartFrame(World, LeaderPawn, FollowerPawn, SyncEndFrame, StepMs);
			}

			FPairedMovementControlEffect EndEffect;
			EndEffect.SessionId   = StoppingSessionId;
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
		LeaderSceneComp->PopWallFinishCameraShot();
		if (LeaderSceneComp->IsInActiveScene())
		{
			LeaderSceneComp->StopPairedContextualAnimScene();
		}
	}
	if (IsValid(FollowerSceneComp))
	{
		FollowerSceneComp->PopWallFinishCameraShot();
		if (FollowerSceneComp->IsInActiveScene())
		{
			FollowerSceneComp->StopPairedContextualAnimScene();
		}
	}

	UE_LOGF(LogPairedMovementAbility,
	        Log,
	        "UGameplayAbility_PairedMovement::StopActivePairedSession finished. SessionId=%llu Reason=%ls",
	        StoppingSessionId,
	        Reason ? Reason : TEXT("Unknown"));
}

void UGameplayAbility_PairedMovement::UnbindActiveSessionListeners()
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
