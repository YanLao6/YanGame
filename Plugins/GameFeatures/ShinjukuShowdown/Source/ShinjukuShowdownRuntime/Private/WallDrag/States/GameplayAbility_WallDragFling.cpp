#include "WallDrag/States/GameplayAbility_WallDragFling.h"

#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraGameplayTags.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "MoverLibrary/MoverAuthorityLibrary.h"
#include "MoverLibrary/MoverGameplayLibrary.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "TimerManager.h"
#include "WallDrag/WallDragGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_WallDragFling)

DEFINE_LOG_CATEGORY_STATIC(LogWallDragFling, Log, All);

namespace
{
	constexpr double FlingAlignmentTimeoutSeconds = 0.45;
	constexpr float FlingAlignmentPollIntervalSeconds = 0.005f;
	constexpr FTimerManagerTimerParameters FlingAlignmentTimerParams{ .bLoop = true, .bMaxOncePerFrame = true };

	FTransform GetFlingTrackRootInScene(const FContextualAnimTrack& Track, const USkeletalMeshComponent& Mesh, const AActor& Actor)
	{
		const FTransform MeshToRoot = Mesh.GetComponentTransform().GetRelativeTransform(Actor.GetActorTransform());
		return MeshToRoot.Inverse() * Track.GetRootTransformAtTime(0.0f);
	}

	// 保持攻守朝向与贴墙摩擦末端切线一致，将守方锚定在贴墙末端（可选沿外法线微外推），使左右镜像 DragEnd 与 DragLoop 无缝衔接。
	bool TryCalculateWallFlingAlignmentTargets(
		const FTransform& AttackerInScene,
		const FTransform& VictimInScene,
		const FVector& VictimLocation,
		const FVector& DragTangentForward,
		const FVector& NudgeOffset,
		FTransform& OutAttackerTarget,
		FTransform& OutVictimTarget)
	{
		const FVector AuthoredForward = AttackerInScene.GetUnitAxis(EAxis::X).GetSafeNormal2D();
		const FVector ActualForward = DragTangentForward.GetSafeNormal2D();
		if (AuthoredForward.IsNearlyZero() || ActualForward.IsNearlyZero())
		{
			return false;
		}

		const FQuat SceneRotation = FRotator(0.0, ActualForward.Rotation().Yaw - AuthoredForward.Rotation().Yaw, 0.0).Quaternion();
		const FVector AnchoredVictimLocation = VictimLocation + NudgeOffset;
		const FTransform SceneToWorld(SceneRotation, AnchoredVictimLocation - SceneRotation.RotateVector(VictimInScene.GetLocation()));
		OutAttackerTarget = AttackerInScene * SceneToWorld;
		OutVictimTarget = VictimInScene * SceneToWorld;
		return !OutAttackerTarget.ContainsNaN() && !OutVictimTarget.ContainsNaN();
	}

	bool IsFlingTransformBlocked(const UWorld& World, const AActor& Actor, const AActor& IgnoredPartner, const FTransform& TargetTransform)
	{
		const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Actor.GetRootComponent());
		if (!Capsule)
		{
			return true;
		}

		constexpr float EncroachEpsilon = 0.15f;
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragFlingOverlap), /*bInTraceComplex=*/false, &Actor);
		FCollisionResponseParams ResponseParams;
		Capsule->InitSweepCollisionParams(QueryParams, ResponseParams);
		QueryParams.AddIgnoredActor(&IgnoredPartner);

		return World.OverlapBlockingTestByChannel(
			TargetTransform.GetLocation(),
			TargetTransform.GetRotation(),
			Capsule->GetCollisionObjectType(),
			Capsule->GetCollisionShape(-EncroachEpsilon),
			QueryParams,
			ResponseParams);
	}
}

UGameplayAbility_WallDragFling::UGameplayAbility_WallDragFling(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	RegisterDefaultStateTrigger(WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling);

	FlingWindupCameraShotTag = WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingWindup;
	FlingReleaseCameraShotTag = WallDragGameplayTags::Camera_Shot_ShinjukuShowdown_WallDrag_FlingRelease;
	FlingCueTag = WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Fling;
	FlingCameraShakeTag = CameraGameplayTags::Camera_Shake_Hit_Heavy;
}

UContextualAnimSceneAsset* UGameplayAbility_WallDragFling::ResolveFlingSceneAsset(const EWallDragWallSide WallSide) const
{
	return WallDragMath::ResolveMirroredSceneAsset(WallSide, LeftWallFlingSceneAsset, RightWallFlingSceneAsset);
}

UAnimMontage* UGameplayAbility_WallDragFling::ResolveReleaseAnimMontage(const EWallDragWallSide WallSide) const
{
	if (WallSide == EWallDragWallSide::RightWall)
	{
		return IsValid(RightWallReleaseAnimMontage) ? RightWallReleaseAnimMontage : LeftWallReleaseAnimMontage;
	}
	return IsValid(LeftWallReleaseAnimMontage) ? LeftWallReleaseAnimMontage : RightWallReleaseAnimMontage;
}

bool UGameplayAbility_WallDragFling::ShouldUseWallWindupBeat(const bool bFromSurfaceDrag, const ESurfaceDragType SurfaceType) const
{
	return bFromSurfaceDrag && SurfaceType == ESurfaceDragType::Wall && IsValid(ResolveFlingSceneAsset(ActiveWallSide));
}

void UGameplayAbility_WallDragFling::OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload)
{
	Super::OnStateEnter(Session, Payload);

	CurrentBeat = EWallDragFlingBeat::None;
	bFlingReleased = false;
	bScheduledDeferredContactClear = false;
	ActivePairContactSessionId = 0;
	ActiveWallSide = EWallDragWallSide::LeftWall;
	ActiveSurfaceType = ESurfaceDragType::Wall;
	bFlingFromSurfaceDrag = false;
	ActiveFlingSceneComp.Reset();
	ActiveReleaseMontage.Reset();

	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	if (!IsValid(Attacker) || !IsValid(Victim))
	{
		FinishSession(/*bWasAborted=*/true, TEXT("FlingMissingParticipant"));
		return;
	}

	AttackerMover = Attacker->FindComponentByClass<UMoverComponent>();
	VictimMover = Victim->FindComponentByClass<UMoverComponent>();

	FVector ForwardOrTangent = Attacker->GetActorForwardVector();
	FVector SurfaceNormal = FVector::UpVector;
	uint64 PendingCarrySessionId = 0;
	uint32 CarryUpdateSequence = 0;

	if (const FWallDragFlingTransitionData* FlingData = Payload.ExtraData.GetPtr<FWallDragFlingTransitionData>())
	{
		bFlingFromSurfaceDrag = FlingData->bFromSurfaceDrag;
		ActiveSurfaceType = FlingData->SurfaceType;
		ActiveWallSide = FlingData->WallSide;
		ForwardOrTangent = FlingData->ForwardOrTangent.IsNearlyZero() ? Attacker->GetActorForwardVector() : FlingData->ForwardOrTangent;
		SurfaceNormal = FlingData->SurfaceNormal.IsNearlyZero() ? FVector::UpVector : FlingData->SurfaceNormal;
		PendingFlingOrigin = FlingData->EndLocation.IsNearlyZero() ? Victim->GetActorLocation() : FlingData->EndLocation;
		PendingCarrySessionId = FlingData->CarrySessionId;
		ActivePairContactSessionId = FlingData->PairContactSessionId;
		CarryUpdateSequence = FlingData->CarryUpdateSequence;
	}
	else
	{
		PendingFlingOrigin = Victim->GetActorLocation();
	}

	PendingFlingNormal = SurfaceNormal.GetSafeNormal();
	PendingFlingForward = ForwardOrTangent.GetSafeNormal2D().IsNearlyZero()
		? Attacker->GetActorForwardVector().GetSafeNormal2D()
		: ForwardOrTangent.GetSafeNormal2D();
	PendingFlingVelocity = WallDragMath::ComputeSafeFlingVelocity(
		bFlingFromSurfaceDrag, ActiveSurfaceType, ForwardOrTangent, SurfaceNormal, FlingMathConfig);

	if (PendingCarrySessionId != 0)
	{
		WallDragMoverUtils::SendCarryEndEffects(AttackerMover.Get(), VictimMover.Get(), PendingCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/false);
	}
	WallDragMoverUtils::ForceStopParticipantsCAS(Attacker, Victim);

	// 仅贴墙摩擦末端进入贴墙终结蓄力节拍（0.5s 镜像 CAS + 特写镜头 1）；空飞/天花板/地面/空间受阻直接纯物理直甩。
	if (ShouldUseWallWindupBeat(bFlingFromSurfaceDrag, ActiveSurfaceType))
	{
		UContextualAnimSceneAsset* FlingSceneAsset = ResolveFlingSceneAsset(ActiveWallSide);
		if (TryStartFlingWindupCAS(FlingSceneAsset, PendingFlingNormal))
		{
			CurrentBeat = EWallDragFlingBeat::AligningWindup;
			UE_LOGF(LogWallDragFling, Log,
				"UGameplayAbility_WallDragFling::OnStateEnter preparing wall windup CAS. WallSide=%d Vel=(%.1f,%.1f,%.1f)",
				static_cast<int32>(ActiveWallSide), PendingFlingVelocity.X, PendingFlingVelocity.Y, PendingFlingVelocity.Z);
			return;
		}
	}

	UE_LOGF(LogWallDragFling, Log,
		"UGameplayAbility_WallDragFling::OnStateEnter direct physics launch. SurfaceDrag=%d SurfaceType=%d Vel=(%.1f,%.1f,%.1f)",
		bFlingFromSurfaceDrag ? 1 : 0, static_cast<int32>(ActiveSurfaceType),
		PendingFlingVelocity.X, PendingFlingVelocity.Y, PendingFlingVelocity.Z);
	ExecuteFlingRelease(/*bEnterReleaseCloseup=*/false);
}

void UGameplayAbility_WallDragFling::OnStateExit(UInteractionSessionComponent* Session, const bool bWasCancelled, const bool bIsTransitioningOut)
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlingAlignmentTimer);
		World->GetTimerManager().ClearTimer(FlingWindupSafetyTimer);
		World->GetTimerManager().ClearTimer(FlingReleaseCloseupTimer);
	}

	CancelPendingFlingAlignment();
	StopActiveFlingCAS();
	StopActiveReleaseMontage();

	if (!bFlingReleased || (bWasCancelled && !bScheduledDeferredContactClear))
	{
		WallDragMoverUtils::ClearPairContacts(AttackerMover.Get(), VictimMover.Get(), ActivePairContactSessionId);
	}

	ActivePairContactSessionId = 0;
	AttackerMover.Reset();
	VictimMover.Reset();

	Super::OnStateExit(Session, bWasCancelled, bIsTransitioningOut);
}

void UGameplayAbility_WallDragFling::EnterWindupCloseupBeat(const bool bScheduleSafetyTimeout)
{
	if (!IsActive() || bFlingReleased)
	{
		return;
	}

	CurrentBeat = EWallDragFlingBeat::WindupCloseup;

	if (UInteractionSessionComponent* Session = GetInteractionSession(); IsValid(Session) && FlingWindupCameraShotTag.IsValid())
	{
		const float SideSign = WallDragMath::GetCameraWallSideSign(ActiveWallSide);
		Session->PushSessionCameraShot(FlingWindupCameraShotTag, FlingWindupCameraShotPriority, SideSign, bApplyWindupCloseupToVictim);
	}

	if (bScheduleSafetyTimeout && FlingWindupSafetyTimeoutSeconds > 0.0f)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(
				FlingWindupSafetyTimer,
				this,
				&ThisClass::CompleteWindupAndExecuteRelease,
				FlingWindupSafetyTimeoutSeconds,
				false);
		}
	}
}

void UGameplayAbility_WallDragFling::CompleteWindupAndExecuteRelease()
{
	if (!IsActive() || bFlingReleased)
	{
		return;
	}

	ExecuteFlingRelease(/*bEnterReleaseCloseup=*/true);
}

void UGameplayAbility_WallDragFling::CompleteReleaseCloseupBeat()
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlingReleaseCloseupTimer);
	}

	StopActiveReleaseMontage();

	if (UInteractionSessionComponent* Session = GetInteractionSession(); IsValid(Session))
	{
		Session->PopSessionCameraShot();
	}

	CurrentBeat = EWallDragFlingBeat::Completed;
	FinishSession(/*bWasAborted=*/false, TEXT("WallFlingReleaseCloseupCompleted"));
}

bool UGameplayAbility_WallDragFling::TryStartFlingWindupCAS(UContextualAnimSceneAsset* FlingSceneAsset, const FVector& SurfaceNormal)
{
	UWorld* World = GetWorld();
	const UInteractionSessionComponent* Session = GetInteractionSession();
	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	if (!World || !IsValid(Attacker) || !IsValid(Victim) || !IsValid(FlingSceneAsset))
	{
		return false;
	}

	UMoverContextualAnimSceneActorComponent* PrimaryComp = Attacker->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = Victim->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(PrimaryComp) || !IsValid(SecondaryComp) || PrimaryComp == SecondaryComp)
	{
		return false;
	}

	FContextualAnimSceneBindings FlingBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    FlingSceneAsset,
		    FContextualAnimSceneBindingContext(Attacker),
		    FContextualAnimSceneBindingContext(Victim),
		    FlingBindings)
	    || !FlingBindings.IsValid() || FlingBindings.Num() != 2)
	{
		return false;
	}

	const FContextualAnimSceneBinding* AttackerBinding = FlingBindings.GetPrimaryBinding();
	if (!AttackerBinding || AttackerBinding->GetActor() != Attacker)
	{
		return false;
	}

	const FContextualAnimSceneBinding& VictimBinding = FlingBindings.GetBindings()[AttackerBinding == &FlingBindings.GetBindings()[0] ? 1 : 0];
	const UContextualAnimSceneAsset* BoundScene = FlingBindings.GetSceneAsset();
	const FName AttackerRole = FlingBindings.GetRoleFromBinding(*AttackerBinding);
	const FName VictimRole = FlingBindings.GetRoleFromBinding(VictimBinding);
	const USkeletalMeshComponent* AttackerMesh = AttackerBinding->GetSkeletalMeshComponent();
	const USkeletalMeshComponent* VictimMesh = VictimBinding.GetSkeletalMeshComponent();

	if (!PrimaryComp->CanEnterAlignedScene(BoundScene, AttackerRole)
	    || !SecondaryComp->CanEnterAlignedScene(BoundScene, VictimRole)
	    || !AttackerMesh || !VictimMesh || !AttackerMesh->GetAnimInstance() || !VictimMesh->GetAnimInstance())
	{
		return false;
	}

	const FContextualAnimTrack& AttackerTrack = FlingBindings.GetAnimTrackFromBinding(*AttackerBinding);
	const FContextualAnimTrack& VictimTrack = FlingBindings.GetAnimTrackFromBinding(VictimBinding);
	const UAnimMontage* AttackerMontage = Cast<UAnimMontage>(AttackerTrack.Animation);
	const UAnimMontage* VictimMontage = Cast<UAnimMontage>(VictimTrack.Animation);
	if (!AttackerMontage || !VictimMontage)
	{
		return false;
	}

	const FTransform AttackerInScene = GetFlingTrackRootInScene(AttackerTrack, *AttackerMesh, *Attacker);
	const FTransform VictimInScene = GetFlingTrackRootInScene(VictimTrack, *VictimMesh, *Victim);

	FTransform AttackerTarget;
	FTransform VictimTarget;
	bool bFoundClearPose = false;
	const FVector SafeOutwardDir = SurfaceNormal.IsNearlyZero() ? PendingFlingVelocity.GetSafeNormal2D() : SurfaceNormal.GetSafeNormal();
	const int32 MaxAttempts = FMath::Max(FlingWallClearanceMaxAttempts, 0);

	for (int32 Attempt = 0; Attempt <= MaxAttempts; ++Attempt)
	{
		const FVector Nudge = SafeOutwardDir * (static_cast<double>(Attempt) * static_cast<double>(FlingWallClearanceNudgeStep));
		if (!TryCalculateWallFlingAlignmentTargets(
			    AttackerInScene,
			    VictimInScene,
			    Victim->GetActorLocation(),
			    PendingFlingForward,
			    Nudge,
			    AttackerTarget,
			    VictimTarget))
		{
			continue;
		}

		if (!IsFlingTransformBlocked(*World, *Attacker, *Victim, AttackerTarget)
		    && !IsFlingTransformBlocked(*World, *Victim, *Attacker, VictimTarget))
		{
			bFoundClearPose = true;
			break;
		}
	}

	if (!bFoundClearPose)
	{
		return false;
	}

	const uint32 SceneId = FlingBindings.GetID();
	const FName AttackerModeName = PrimaryComp->GetMovementModeNameForScene(BoundScene, AttackerRole);
	const FName VictimModeName = SecondaryComp->GetMovementModeNameForScene(BoundScene, VictimRole);
	const float SchedulingDelaySeconds = UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(Attacker);
	const float AttackerDuration = AttackerMontage->GetPlayLength() / FMath::Max(FMath::Abs(AttackerMontage->RateScale), KINDA_SMALL_NUMBER);
	const float VictimDuration = VictimMontage->GetPlayLength() / FMath::Max(FMath::Abs(VictimMontage->RateScale), KINDA_SMALL_NUMBER);
	const float DurationSeconds = FMath::Max(AttackerDuration, VictimDuration) + SchedulingDelaySeconds + 1.0f;

	if (!PrimaryComp->BeginAlignedScenePreparation(SceneId, AttackerModeName, AttackerTarget, DurationSeconds, SchedulingDelaySeconds))
	{
		return false;
	}
	if (!SecondaryComp->BeginAlignedScenePreparation(SceneId, VictimModeName, VictimTarget, DurationSeconds, SchedulingDelaySeconds))
	{
		PrimaryComp->CancelAlignedScenePreparation(SceneId);
		return false;
	}

	PendingFlingBindings = MoveTemp(FlingBindings);
	PendingFlingPrimaryComp = PrimaryComp;
	PendingFlingSecondaryComp = SecondaryComp;
	PendingFlingBindings.FindBindingByActor(Attacker)->GetContext().SetExternalTransform(PrimaryComp->AlignmentOffset * AttackerTarget);
	PendingFlingBindings.FindBindingByActor(Victim)->GetContext().SetExternalTransform(SecondaryComp->AlignmentOffset * VictimTarget);

	FlingAlignmentDeadline = World->GetTimeSeconds() + FlingAlignmentTimeoutSeconds;
	World->GetTimerManager().SetTimer(FlingAlignmentTimer, this, &ThisClass::PollFlingAlignment, FlingAlignmentPollIntervalSeconds, FlingAlignmentTimerParams);
	return true;
}

void UGameplayAbility_WallDragFling::PollFlingAlignment()
{
	if (!IsActive() || bFlingReleased || CurrentBeat != EWallDragFlingBeat::AligningWindup)
	{
		CancelPendingFlingAlignment();
		return;
	}

	UMoverContextualAnimSceneActorComponent* PrimaryComp = PendingFlingPrimaryComp.Get();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = PendingFlingSecondaryComp.Get();
	const uint32 SceneId = PendingFlingBindings.GetID();
	const UWorld* World = GetWorld();

	if (IsValid(PrimaryComp) && IsValid(SecondaryComp)
	    && PrimaryComp->IsAlignedForScene(SceneId) && SecondaryComp->IsAlignedForScene(SceneId))
	{
		if (World)
		{
			World->GetTimerManager().ClearTimer(FlingAlignmentTimer);
		}

		FContextualAnimSceneBindings ReadyBindings = MoveTemp(PendingFlingBindings);
		PendingFlingBindings.Reset();
		PendingFlingPrimaryComp.Reset();
		PendingFlingSecondaryComp.Reset();
		FlingAlignmentDeadline = 0.0;

		if (!PrimaryComp->IsInActiveScene() && !SecondaryComp->IsInActiveScene()
		    && PrimaryComp->StartPreparedContextualAnimScene(ReadyBindings))
		{
			ActiveFlingSceneComp = PrimaryComp;
			PrimaryComp->OnLeftSceneDelegate.AddUniqueDynamic(this, &ThisClass::OnFlingCASLeftScene);
			EnterWindupCloseupBeat(/*bScheduleSafetyTimeout=*/true);
			return;
		}

		PrimaryComp->CancelAlignedScenePreparation(SceneId);
		SecondaryComp->CancelAlignedScenePreparation(SceneId);
		ExecuteFlingRelease(/*bEnterReleaseCloseup=*/false);
		return;
	}

	if (!IsValid(PrimaryComp) || !IsValid(SecondaryComp) || !World || World->GetTimeSeconds() >= FlingAlignmentDeadline)
	{
		UE_LOGF(LogWallDragFling, Warning,
			"UGameplayAbility_WallDragFling::PollFlingAlignment timed out -> direct physics fallback. SceneId=%u", SceneId);
		CancelPendingFlingAlignment();
		ExecuteFlingRelease(/*bEnterReleaseCloseup=*/false);
	}
}

void UGameplayAbility_WallDragFling::CancelPendingFlingAlignment()
{
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FlingAlignmentTimer);
	}

	const uint32 SceneId = PendingFlingBindings.GetID();
	PendingFlingBindings.Reset();
	FlingAlignmentDeadline = 0.0;

	UMoverContextualAnimSceneActorComponent* PrimaryComp = PendingFlingPrimaryComp.Get();
	UMoverContextualAnimSceneActorComponent* SecondaryComp = PendingFlingSecondaryComp.Get();
	PendingFlingPrimaryComp.Reset();
	PendingFlingSecondaryComp.Reset();

	if (SceneId != 0)
	{
		if (IsValid(PrimaryComp))
		{
			PrimaryComp->CancelAlignedScenePreparation(SceneId);
		}
		if (IsValid(SecondaryComp))
		{
			SecondaryComp->CancelAlignedScenePreparation(SceneId);
		}
	}
}

void UGameplayAbility_WallDragFling::OnFlingCASLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent)
{
	if (IsActive() && !bFlingReleased && SceneActorComponent == ActiveFlingSceneComp.Get())
	{
		CompleteWindupAndExecuteRelease();
	}
}

void UGameplayAbility_WallDragFling::ExecuteFlingRelease(const bool bEnterReleaseCloseup)
{
	if (bFlingReleased)
	{
		return;
	}
	bFlingReleased = true;

	UWorld* World = GetWorld();
	if (World)
	{
		World->GetTimerManager().ClearTimer(FlingWindupSafetyTimer);
	}

	CancelPendingFlingAlignment();
	StopActiveFlingCAS();

	UInteractionSessionComponent* Session = GetInteractionSession();
	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	UMoverComponent* PrimaryMover = AttackerMover.Get();
	UMoverComponent* TargetMover = VictimMover.Get();
	UAbilitySystemComponent* SourceASC = IsValid(Attacker) ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Attacker) : nullptr;
	UAbilitySystemComponent* TargetASC = IsValid(Victim) ? UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(Victim) : nullptr;

	// 1. 特写镜头 1 -> 特写镜头 2 的无缝切换或即时回收。
	bool bPushedReleaseCloseupCamera = false;
	if (IsValid(Session))
	{
		if (bEnterReleaseCloseup && FlingReleaseCameraShotTag.IsValid() && FlingReleaseCloseupDurationSeconds > 0.0f)
		{
			const float SideSign = WallDragMath::GetCameraWallSideSign(ActiveWallSide);
			bPushedReleaseCloseupCamera = Session->PushSessionCameraShot(
				FlingReleaseCameraShotTag, FlingReleaseCameraShotPriority, SideSign, bApplyReleaseCloseupToVictim);
		}
		else
		{
			Session->PopSessionCameraShot();
		}

		// 2. 释放前先解除守方抓取与眩晕控制效果，确保守方被抛飞后可正常空中 Break。
		Session->RemoveVictimControlEffects();
	}

	// 3. 攻方保留有限水平收势惯性（竖直归零防升空）。
	if (IsValid(PrimaryMover) && IsValid(Attacker))
	{
		const FVector AttackerDir2D = !PendingFlingForward.IsNearlyZero()
			? PendingFlingForward.GetSafeNormal2D()
			: Attacker->GetActorForwardVector().GetSafeNormal2D();
		const double FollowSpeed = FMath::Min(Attacker->GetVelocity().Size2D(), static_cast<double>(AttackerFlingFollowThroughSpeed));
		const FVector AttackerReleaseVel = AttackerDir2D * FollowSpeed;
		UMoverAuthorityLibrary::ApplyChaosVelocity(PrimaryMover, AttackerReleaseVel, /*bOverrideVelocity=*/true, /*bScheduleForSync=*/true);
	}

	// 4. 守方执行禁止落地、物理击飞、终结伤害与防连抓免疫保护。
	if (IsValid(TargetMover) && NoLandingDurationSeconds > 0.0f)
	{
		UMoverAuthorityLibrary::ApplyNoLanding(TargetMover, NoLandingDurationSeconds);
	}

	if (IsValid(SourceASC) && IsValid(TargetASC))
	{
		if (FlingLaunchEffect)
		{
			UMoverGameplayLibrary::ApplyLaunchEffectToTarget(SourceASC, TargetASC, FlingLaunchEffect, PendingFlingVelocity);
		}
		else if (IsValid(TargetMover))
		{
			UMoverAuthorityLibrary::ApplyChaosVelocity(TargetMover, PendingFlingVelocity, /*bOverrideVelocity=*/true, /*bScheduleForSync=*/true);
		}

		const TSubclassOf<UGameplayEffect> DamageEffectClass = bFlingFromSurfaceDrag ? FlingDamageWallEffect : FlingDamageAirEffect;
		if (DamageEffectClass && IsValid(Session))
		{
			Session->ApplyEffectToVictim(DamageEffectClass, /*bTrackAsVictimControl=*/false, this);
		}
		if (ImmunityEffect && IsValid(Session))
		{
			Session->ApplyEffectToVictim(ImmunityEffect, /*bTrackAsVictimControl=*/false, this);
		}
	}

	// 5. 延迟一小段分离保护窗口后再恢复攻守胶囊碰撞，避免击飞瞬间重叠弹飞。
	bScheduledDeferredContactClear = false;
	const float ClearDelaySeconds = FMath::Max(0.0f, FlingPairContactClearDelaySeconds);
	if (ClearDelaySeconds > 0.0f)
	{
		WallDragMoverUtils::ClearPairContacts(PrimaryMover, TargetMover, ActivePairContactSessionId, INDEX_NONE, ClearDelaySeconds);
		bScheduledDeferredContactClear = true;
	}
	else
	{
		WallDragMoverUtils::ClearPairContacts(PrimaryMover, TargetMover, ActivePairContactSessionId);
	}

	if (IsValid(Session))
	{
		Session->TriggerGameplayCue(FlingCueTag, PendingFlingOrigin, PendingFlingNormal);
		Session->PlayCameraShakeOnParticipants(FlingCameraShakeTag, FlingCameraShakeScale);
	}

	UE_LOGF(LogWallDragFling, Log,
		"UGameplayAbility_WallDragFling::ExecuteFlingRelease launched. SurfaceDrag=%d ReleaseCloseup=%d Vel=(%.1f,%.1f,%.1f)",
		bFlingFromSurfaceDrag ? 1 : 0, bEnterReleaseCloseup ? 1 : 0,
		PendingFlingVelocity.X, PendingFlingVelocity.Y, PendingFlingVelocity.Z);

	// 6. 脱手抛出瞬间节拍：按左右墙方位播放预留的脱手收势动画槽位（当前留空则安全跳过）并维持短特写 2。
	if (bEnterReleaseCloseup)
	{
		float ReleaseMontageDuration = 0.0f;
		if (UAnimMontage* ReleaseMontage = ResolveReleaseAnimMontage(ActiveWallSide); IsValid(ReleaseMontage) && IsValid(Attacker))
		{
			if (const USkeletalMeshComponent* MeshComp = Attacker->FindComponentByClass<USkeletalMeshComponent>())
			{
				if (UAnimInstance* AnimInstance = MeshComp->GetAnimInstance())
				{
					const float PlayedLen = AnimInstance->Montage_Play(ReleaseMontage);
					if (PlayedLen > 0.0f)
					{
						ActiveReleaseMontage = ReleaseMontage;
						ReleaseMontageDuration = PlayedLen;
					}
				}
			}
		}

		const float CameraDuration = bPushedReleaseCloseupCamera ? FMath::Max(0.0f, FlingReleaseCloseupDurationSeconds) : 0.0f;
		const float ReleaseBeatDuration = FMath::Max(CameraDuration, ReleaseMontageDuration);
		if (ReleaseBeatDuration > KINDA_SMALL_NUMBER && World != nullptr)
		{
			CurrentBeat = EWallDragFlingBeat::ReleaseCloseup;
			World->GetTimerManager().SetTimer(
				FlingReleaseCloseupTimer,
				this,
				&ThisClass::CompleteReleaseCloseupBeat,
				ReleaseBeatDuration,
				false);
			return;
		}

		CompleteReleaseCloseupBeat();
		return;
	}

	CurrentBeat = EWallDragFlingBeat::Completed;
	FinishSession(/*bWasAborted=*/false, TEXT("DirectFlingCompleted"));
}

void UGameplayAbility_WallDragFling::StopActiveFlingCAS()
{
	UMoverContextualAnimSceneActorComponent* FlingComp = ActiveFlingSceneComp.Get();
	if (IsValid(FlingComp))
	{
		FlingComp->OnLeftSceneDelegate.RemoveDynamic(this, &ThisClass::OnFlingCASLeftScene);
		if (FlingComp->IsInActiveScene())
		{
			FlingComp->ForceLeaveActiveScene();
		}
	}
	ActiveFlingSceneComp.Reset();

	const UInteractionSessionComponent* Session = GetInteractionSession();
	WallDragMoverUtils::ForceStopParticipantsCAS(GetAvatarActorFromActorInfo(), IsValid(Session) ? Session->GetVictim() : nullptr);
}

void UGameplayAbility_WallDragFling::StopActiveReleaseMontage()
{
	UAnimMontage* PlayingMontage = ActiveReleaseMontage.Get();
	ActiveReleaseMontage.Reset();
	if (!IsValid(PlayingMontage))
	{
		return;
	}

	if (const AActor* Attacker = GetAvatarActorFromActorInfo(); IsValid(Attacker))
	{
		if (const USkeletalMeshComponent* MeshComp = Attacker->FindComponentByClass<USkeletalMeshComponent>())
		{
			if (UAnimInstance* AnimInstance = MeshComp->GetAnimInstance(); IsValid(AnimInstance) && AnimInstance->Montage_IsPlaying(PlayingMontage))
			{
				AnimInstance->Montage_Stop(0.15f, PlayingMontage);
			}
		}
	}
}
