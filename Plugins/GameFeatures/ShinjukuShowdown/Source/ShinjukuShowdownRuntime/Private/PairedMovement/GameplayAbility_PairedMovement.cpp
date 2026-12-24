#include "PairedMovement/GameplayAbility_PairedMovement.h"

#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "PairedMovement/PairedSceneActorComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_PairedMovement)

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementAbility, Log, All);

namespace
{
	constexpr float WallFinishStopFallbackExtraSeconds = 0.45f;
}

UGameplayAbility_PairedMovement::UGameplayAbility_PairedMovement(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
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

bool UGameplayAbility_PairedMovement::BuildSessionMotionParams(APawn& Leader, APawn& Follower, FPairedMovementMotionParams& OutParams) const
{
	OutParams = MotionParams;

	const bool bHasAnyWallFinishScene = IsValid(LeftWallFinishSceneAsset) || IsValid(RightWallFinishSceneAsset);
	if (!bHasAnyWallFinishScene)
	{
		OutParams.WallParams.bEnableWallFinish = false;
	}
	else if (OutParams.WallParams.bEnableWallFinish && bUseWallFinishSceneDuration)
	{
		const float RightDur = UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(RightWallFinishSceneAsset);
		const float LeftDur = UPairedSceneActorComponent::ComputeSceneEffectiveDurationSeconds(LeftWallFinishSceneAsset);
		const float DerivedDuration = FMath::Max(RightDur, LeftDur);
		if (DerivedDuration > 0.05f)
		{
			OutParams.WallParams.WallFinishDurationSeconds = DerivedDuration;
		}
	}

	if (bUseSceneAuthoredRelativeOffset)
	{
		if (IsValid(LeftWallSceneAsset))
		{
			FVector LeftDerivedOffset = FVector::ZeroVector;
			float LeftDerivedYaw = 0.0f;
			if (UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(*LeftWallSceneAsset, Leader, Follower, LeftDerivedOffset, LeftDerivedYaw))
			{
				OutParams.WallParams.LeftWallFollowerOffset = LeftDerivedOffset;
				OutParams.WallParams.LeftWallFollowerYawDegrees = LeftDerivedYaw;
			}
		}

		if (IsValid(RightWallSceneAsset))
		{
			FVector RightDerivedOffset = FVector::ZeroVector;
			float RightDerivedYaw = 0.0f;
			if (UPairedSceneActorComponent::ComputeRelativeOffsetFromSceneAsset(*RightWallSceneAsset, Leader, Follower, RightDerivedOffset, RightDerivedYaw))
			{
				OutParams.WallParams.RightWallFollowerOffset = RightDerivedOffset;
				OutParams.WallParams.RightWallFollowerYawDegrees = RightDerivedYaw;
			}
		}
	}

	return true;
}

void UGameplayAbility_PairedMovement::BuildSceneSessionConfig(
	APawn& Leader,
	APawn& Follower,
	const FPairedMovementMotionParams& EffectiveParams,
	FPairedSceneSessionConfig& OutConfig) const
{
	Super::BuildSceneSessionConfig(Leader, Follower, EffectiveParams, OutConfig);

	OutConfig.LeftWallSceneAsset = LeftWallSceneAsset;
	OutConfig.RightWallSceneAsset = RightWallSceneAsset;
	OutConfig.LeftWallFinishSceneAsset = LeftWallFinishSceneAsset;
	OutConfig.RightWallFinishSceneAsset = RightWallFinishSceneAsset;
	OutConfig.WallFinishCameraShot.ShotTag = WallFinishCameraShotTag;
	OutConfig.WallFinishCameraShot.PriorityOverride = WallFinishCameraShotPriority;
	OutConfig.WallFinishCameraShot.bApplyToFollower = bApplyWallFinishCameraToFollower;
	OutConfig.WallFinishCameraShot.bUseWallSideAsScalar = true;
}

float UGameplayAbility_PairedMovement::ComputeWatchdogExtraSessionDuration(const FPairedMovementMotionParams& EffectiveParams) const
{
	return EffectiveParams.WallParams.bEnableWallFinish
		? FMath::Max(0.0f, EffectiveParams.WallParams.WallFinishDurationSeconds)
		: 0.0f;
}

void UGameplayAbility_PairedMovement::OnPairedSessionStarted(APawn& Leader, APawn& Follower, const FPairedMovementMotionParams& EffectiveParams)
{
	ActiveCasWallState = EPairedWallState::None;
	ActiveCasPhase = EPairedMovementPhase::Active;
	ActiveSceneAsset = SceneAsset;
	bWallFinishPending = false;
}

void UGameplayAbility_PairedMovement::OnPairedInputReleased(const float TimeHeld)
{
	if (IsSessionRunning())
	{
		if (const UMoverComponent* LeaderMover = GetActiveLeaderMover(); IsValid(LeaderMover))
		{
			const FMoverTimeStep& LastTimeStep = LeaderMover->GetLastTimeStep();
			const FPairedMovementSyncState* PairedState = LeaderMover->GetSyncState().SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
			if (PairedState && PairedState->SessionId == GetActiveSessionId() && PairedState->IsActive(LastTimeStep))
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
	}

	Super::OnPairedInputReleased(TimeHeld);
}

void UGameplayAbility_PairedMovement::OnPairedLeaderMoverActiveFrame(const FMoverSyncState& SyncState, const FPairedMovementSyncState& PairedState)
{
	if (PairedState.IsInWallFinish())
	{
		bWallFinishPending = false;
	}
	if (PairedState.WallState != ActiveCasWallState || PairedState.Phase != ActiveCasPhase)
	{
		TrySwitchActiveSceneForState(PairedState.WallState, PairedState.Phase);
	}
}

void UGameplayAbility_PairedMovement::OnPairedSessionStopping(APawn* Leader, APawn* Follower, const bool bCompletedNaturally, const TCHAR* Reason)
{
	ActiveCasWallState = EPairedWallState::None;
	ActiveCasPhase = EPairedMovementPhase::Active;
	ActiveSceneAsset.Reset();
	bWallFinishPending = false;

	Super::OnPairedSessionStopping(Leader, Follower, bCompletedNaturally, Reason);
}

void UGameplayAbility_PairedMovement::TrySwitchActiveSceneForState(
	const EPairedWallState NewWallState,
	const EPairedMovementPhase NewPhase)
{
	const uint64 SessionId = GetActiveSessionId();
	if (!IsActive() || !IsSessionRunning() || SessionId == 0)
	{
		return;
	}
	if (IsGracefulStopPending() && NewPhase != EPairedMovementPhase::WallFinish)
	{
		return;
	}

	APawn* Leader = GetActiveLeaderPawn();
	APawn* Follower = GetActiveFollowerPawn();
	UPairedSceneActorComponent* LeaderSceneComp = GetActiveLeaderSceneComp();
	if (!IsValid(Leader) || !IsValid(Follower) || !IsValid(LeaderSceneComp) || !Leader->HasAuthority())
	{
		return;
	}

	const EPairedWallState PrevWallState = ActiveCasWallState;
	const EPairedMovementPhase PrevPhase = ActiveCasPhase;
	const bool bIsWallFinish = (NewPhase == EPairedMovementPhase::WallFinish);
	UContextualAnimSceneAsset* TargetSceneAsset = ResolveSceneAssetForState(NewWallState, NewPhase);
	if (!IsValid(TargetSceneAsset))
	{
		ActiveCasWallState = NewWallState;
		ActiveCasPhase = NewPhase;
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
		UE_LOGF(LogPairedMovementAbility, Warning,
			"UGameplayAbility_PairedMovement::TrySwitchActiveSceneForState failed to build CAS bindings. SessionId=%llu WallState=%u->%u Phase=%u->%u Asset=%ls",
			SessionId,
			static_cast<uint32>(PrevWallState),
			static_cast<uint32>(NewWallState),
			static_cast<uint32>(PrevPhase),
			static_cast<uint32>(NewPhase),
			*GetNameSafe(TargetSceneAsset));
		return;
	}

	if (LeaderSceneComp->SwitchPairedContextualAnimScene(NewBindings, SessionId, bIsWallFinish ? false : bLoopSceneAnimation, bIsWallFinish))
	{
		ActiveCasWallState = NewWallState;
		ActiveCasPhase = NewPhase;
		ActiveSceneAsset = TargetSceneAsset;
		UE_LOGF(LogPairedMovementAbility, Log,
			"UGameplayAbility_PairedMovement::TrySwitchActiveSceneForState switched CAS. SessionId=%llu WallState=%u->%u Phase=%u->%u Asset=%ls",
			SessionId,
			static_cast<uint32>(PrevWallState),
			static_cast<uint32>(NewWallState),
			static_cast<uint32>(PrevPhase),
			static_cast<uint32>(NewPhase),
			*GetNameSafe(TargetSceneAsset));
	}
}

void UGameplayAbility_PairedMovement::RequestWallFinishStop(const TCHAR* Reason, const float FinishDurationSeconds)
{
	const uint64 SessionId = GetActiveSessionId();
	if (!IsSessionRunning() || SessionId == 0 || IsGracefulStopPending() || bWallFinishPending)
	{
		return;
	}

	UWorld* World = GetWorld();
	APawn* Leader = GetActiveLeaderPawn();
	APawn* Follower = GetActiveFollowerPawn();
	UMoverComponent* LeaderMover = GetActiveLeaderMover();
	UMoverComponent* FollowerMover = GetActiveFollowerMover();
	if (!World || !IsValid(Leader) || !IsValid(LeaderMover))
	{
		RequestGracefulSessionStop(Reason);
		return;
	}

	int32 FinishStartFrame = INDEX_NONE;
	double StepMs = 0.0;
	UE::PairedMovement::ComputeSynchronizedStartFrame(World, Leader, Follower, FinishStartFrame, StepMs);

	const float SafeFinishDuration = FMath::Max(0.05f, FinishDurationSeconds);
	const double SafeStepSeconds = (StepMs > UE_SMALL_NUMBER) ? (StepMs * 0.001) : (1.0 / 60.0);
	const int32 FinishFrames = FMath::Max(1, FMath::CeilToInt32(static_cast<double>(SafeFinishDuration) / SafeStepSeconds));
	const int32 ExpectedEndFrame = (FinishStartFrame != INDEX_NONE) ? (FinishStartFrame + FinishFrames) : INDEX_NONE;

	bWallFinishPending = true;

	FPairedMovementControlEffect FinishEffect;
	FinishEffect.SessionId = SessionId;
	FinishEffect.bEnterWallFinish = true;
	FinishEffect.WallFinishDurationSeconds = SafeFinishDuration;

	const bool bLeaderSubmitted = UE::PairedMovement::SubmitControlEffect(*LeaderMover, FinishEffect, FinishStartFrame);
	const bool bFollowerSubmitted = IsValid(FollowerMover)
		? UE::PairedMovement::SubmitControlEffect(*FollowerMover, FinishEffect, FinishStartFrame)
		: true;

	const int32 CurrentFrame = LeaderMover->GetLastTimeStep().ServerFrame;
	const float EstimatedDelaySeconds = (FinishStartFrame != INDEX_NONE && CurrentFrame != INDEX_NONE && StepMs > 0.0)
		? FMath::Max(0.0f, static_cast<float>(FinishStartFrame - CurrentFrame) * static_cast<float>(StepMs * 0.001))
		: 0.35f;

	MarkCustomGracefulStopPending(
		ExpectedEndFrame,
		Reason ? Reason : TEXT("WallFinishStop"),
		EstimatedDelaySeconds + SafeFinishDuration + WallFinishStopFallbackExtraSeconds,
		/*bInEndEffectAlreadySubmitted=*/false);

	UE_LOGF(LogPairedMovementAbility, Log,
		"UGameplayAbility_PairedMovement::RequestWallFinishStop scheduled. SessionId=%llu Reason=%ls CurrentFrame=%d FinishStartFrame=%d ExpectedEndFrame=%d FinishDur=%.3fs LeaderSub=%d FollowerSub=%d",
		SessionId,
		Reason ? Reason : TEXT("WallFinishStop"),
		CurrentFrame,
		FinishStartFrame,
		ExpectedEndFrame,
		SafeFinishDuration,
		bLeaderSubmitted ? 1 : 0,
		bFollowerSubmitted ? 1 : 0);
}
