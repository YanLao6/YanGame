#include "WallDrag/States/GameplayAbility_WallDragSurfaceDrag.h"

#include "Abilities/StateMachine/AbilityStateTransition.h"
#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "Camera/CameraGameplayTags.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "MoverComponent.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "WallDrag/States/WallDragTransitions.h"
#include "WallDrag/WallDragGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_WallDragSurfaceDrag)

DEFINE_LOG_CATEGORY_STATIC(LogWallDragSurfaceDrag, Log, All);

UGameplayAbility_WallDragSurfaceDrag::UGameplayAbility_WallDragSurfaceDrag(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	RegisterDefaultStateTrigger(WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_WallDrag);

	FallbackFlingStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling;
	DragImpactCueTag = WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Impact;
	DefaultScrapeCueTag = WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Default;
	DragStepCameraShakeTag = CameraGameplayTags::Camera_Shake_Hit_Light;

	UWallDragTransition_GrindEnd* GrindEndTransition = CreateDefaultSubobject<UWallDragTransition_GrindEnd>(TEXT("GrindEndTransition"));
	UAbilityTransition_InputRelease* InputReleaseTransition = CreateDefaultSubobject<UAbilityTransition_InputRelease>(TEXT("InputReleaseTransition"));
	InputReleaseTransition->NextStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling;

	Transitions.Add(GrindEndTransition);
	Transitions.Add(InputReleaseTransition);
}

UContextualAnimSceneAsset* UGameplayAbility_WallDragSurfaceDrag::ResolveDragLoopSceneAsset(const ESurfaceDragType SurfaceType, const EWallDragWallSide WallSide) const
{
	if (SurfaceType == ESurfaceDragType::Ground)
	{
		if (IsValid(GroundDragLoopSceneAsset))
		{
			return GroundDragLoopSceneAsset;
		}
		return bUseWallSceneFallbackForGround
			? WallDragMath::ResolveMirroredSceneAsset(WallSide, LeftWallDragLoopSceneAsset, RightWallDragLoopSceneAsset)
			: nullptr;
	}

	if (SurfaceType == ESurfaceDragType::Wall)
	{
		return WallDragMath::ResolveMirroredSceneAsset(WallSide, LeftWallDragLoopSceneAsset, RightWallDragLoopSceneAsset);
	}

	return nullptr;
}

FGameplayTag UGameplayAbility_WallDragSurfaceDrag::ResolveScrapeCueTag(const EPhysicalSurface SurfaceType) const
{
	if (const FGameplayTag* Found = SurfaceScrapeCueTags.Find(SurfaceType); Found && Found->IsValid())
	{
		return *Found;
	}
	return DefaultScrapeCueTag;
}

void UGameplayAbility_WallDragSurfaceDrag::ResolveYawOffsetsForWallSide(const EWallDragWallSide WallSide, float& OutAttackerYawOffset, float& OutVictimYawOffset) const
{
	if (WallSide == EWallDragWallSide::RightWall)
	{
		OutAttackerYawOffset = RightWallAttackerYawOffsetFromTangent;
		OutVictimYawOffset = RightWallVictimYawOffsetFromTangent;
		return;
	}
	OutAttackerYawOffset = LeftWallAttackerYawOffsetFromTangent;
	OutVictimYawOffset = LeftWallVictimYawOffsetFromTangent;
}

void UGameplayAbility_WallDragSurfaceDrag::OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload)
{
	Super::OnStateEnter(Session, Payload);

	ActiveWallGrindSessionId = 0;
	PendingCarrySessionId = 0;
	ActivePairContactSessionId = 0;
	CarryUpdateSequence = 0;
	ActiveSurfaceType = ExpectedSurfaceType;
	ActiveWallSide = EWallDragWallSide::LeftWall;
	bHasTransitionedWallToGround = false;
	CachedSurfaceTangent = FVector::ForwardVector;
	CachedSurfaceNormal = FVector::UpVector;
	CachedSurfaceLocation = FVector::ZeroVector;
	ActiveDragSceneComp.Reset();

	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	if (!IsValid(Attacker) || !IsValid(Victim))
	{
		if (IsValid(Session))
		{
			Session->AbortSession(TEXT("SurfaceDragMissingParticipants"));
		}
		return;
	}

	UMoverComponent* PrimaryMover = Attacker->FindComponentByClass<UMoverComponent>();
	UMoverComponent* TargetMover = Victim->FindComponentByClass<UMoverComponent>();
	AttackerMover = PrimaryMover;
	VictimMover = TargetMover;

	const FWallDragSurfaceTransitionData* SurfaceData = Payload.ExtraData.GetPtr<FWallDragSurfaceTransitionData>();
	if (SurfaceData)
	{
		ActiveSurfaceType = SurfaceData->TraceResult.SurfaceType;
		ActiveWallSide = SurfaceData->WallSide;
		PendingCarrySessionId = SurfaceData->CarrySessionId;
		ActivePairContactSessionId = SurfaceData->PairContactSessionId;
		CarryUpdateSequence = SurfaceData->CarryUpdateSequence;
		bHasTransitionedWallToGround = SurfaceData->bHasTransitionedWallToGround;
		CachedSurfaceTangent = SurfaceData->TraceResult.InitialTangent.IsNearlyZero() ? Attacker->GetActorForwardVector() : SurfaceData->TraceResult.InitialTangent;
		CachedSurfaceNormal = SurfaceData->TraceResult.InitialSurfaceNormal.IsNearlyZero() ? SurfaceData->ImpactNormal : SurfaceData->TraceResult.InitialSurfaceNormal;
		CachedSurfaceLocation = SurfaceData->ImpactPoint.IsNearlyZero() ? Victim->GetActorLocation() : SurfaceData->ImpactPoint;
	}
	else
	{
		CachedSurfaceTangent = Attacker->GetActorForwardVector();
		CachedSurfaceNormal = FVector::UpVector;
		CachedSurfaceLocation = Victim->GetActorLocation();
	}

	UWallGrindAuthorityComponent* GrindComp = UWallGrindAuthorityComponent::FindOrCreate(Attacker);
	if (!IsValid(PrimaryMover) || !IsValid(GrindComp) || !SurfaceData || SurfaceData->TraceResult.SurfacePath.Num() < 2)
	{
		if (PendingCarrySessionId != 0)
		{
			WallDragMoverUtils::SendCarryEndEffects(PrimaryMover, TargetMover, PendingCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/false);
			PendingCarrySessionId = 0;
		}
		if (IsValid(PrimaryMover) && PrimaryMover->IsBackendAsync() && FallbackFlingStateTag.IsValid())
		{
			FWallDragFlingTransitionData FallbackData;
			FallbackData.bFromSurfaceDrag = true;
			FallbackData.SurfaceType = ActiveSurfaceType;
			FallbackData.WallSide = ActiveWallSide;
			FallbackData.ForwardOrTangent = CachedSurfaceTangent;
			FallbackData.SurfaceNormal = CachedSurfaceNormal;
			FallbackData.EndLocation = CachedSurfaceLocation;
			FallbackData.PairContactSessionId = ActivePairContactSessionId;

			FAbilityStateTransitionPayload FallbackPayload;
			FallbackPayload.TargetActor = Victim;
			FallbackPayload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(MoveTemp(FallbackData));
			TransitionToState(FallbackFlingStateTag, FallbackPayload);
		}
		return;
	}

	float AttackerRadius = 34.0f;
	float AttackerHalfHeight = 90.0f;
	float VictimRadius = 34.0f;
	float VictimHalfHeight = 90.0f;
	WallDragMoverUtils::GetPawnCapsuleDimensions(*Attacker, AttackerRadius, AttackerHalfHeight);
	WallDragMoverUtils::GetPawnCapsuleDimensions(*Victim, VictimRadius, VictimHalfHeight);

	float ConfigAttackerYaw = 0.0f;
	float ConfigVictimYaw = 0.0f;
	ResolveYawOffsetsForWallSide(ActiveWallSide, ConfigAttackerYaw, ConfigVictimYaw);

	FTransform AttackerInScene = FTransform::Identity;
	FTransform VictimInScene = FTransform::Identity;
	UContextualAnimSceneAsset* DragSceneAsset = ResolveDragLoopSceneAsset(ActiveSurfaceType, ActiveWallSide);
	const bool bHasCASRoots = bDeriveWallOffsetFromCAS
		&& WallDragMoverUtils::TryExtractSceneFrameZeroRoots(DragSceneAsset, *Attacker, *Victim, AttackerInScene, VictimInScene);

	FVector AttackerOffset = FVector::ZeroVector;
	FVector VictimOffset = FVector::ZeroVector;
	float AttackerYawOffset = ConfigAttackerYaw;
	float VictimYawOffset = ConfigVictimYaw;
	WallDragMath::ComputeSurfaceFrameFormationOffsets(
		ActiveSurfaceType,
		AttackerInScene,
		VictimInScene,
		AttackerRadius,
		VictimRadius,
		WallPairNormalGap,
		GroundPairLateralOffset,
		GroundPairTrailingOffset,
		bHasCASRoots,
		ConfigAttackerYaw,
		ConfigVictimYaw,
		AttackerOffset,
		VictimOffset,
		AttackerYawOffset,
		VictimYawOffset);

	UnbindWallGrindCallbacks();
	BoundWallGrindComp = GrindComp;
	WallGrindStartedHandle = GrindComp->OnPairStarted.AddUObject(this, &ThisClass::HandleWallGrindStarted);
	WallGrindStepHandle = GrindComp->OnPairDistanceStep.AddUObject(this, &ThisClass::HandleWallGrindDistanceStep);

	UWallGrindAuthorityComponent::FExternalPairStartParams StartParams;
	StartParams.Target = Victim;
	StartParams.TraceResult = SurfaceData->TraceResult;
	StartParams.AttackerFrameOffset = AttackerOffset;
	StartParams.VictimFrameOffset = VictimOffset;
	StartParams.EntrySpeed = FMath::Max(SurfaceData->TraceResult.EntrySpeed, MinDragEntrySpeed);
	StartParams.Deceleration = DragDeceleration;
	StartParams.MaxGrindDurationSeconds = MaxDragDurationSeconds;
	StartParams.PullDurationMs = (Attacker->GetNetMode() != NM_Standalone) ? 0.0f : PullDurationMs;
	StartParams.EaseExponent = PullEaseExponent;
	StartParams.MaxHoldSpeed = MaxHoldSpeed;
	StartParams.GrindDelayMs = GrindDelayMs;
	StartParams.DistanceStepIntervalCm = DistanceStepIntervalCm;
	StartParams.bControlAttackerOrientation = true;
	StartParams.AttackerYawOffsetFromTangent = AttackerYawOffset;
	StartParams.bControlVictimOrientation = true;
	StartParams.VictimYawOffsetFromTangent = VictimYawOffset;
	StartParams.PreferredGrindMode = PreferredGrindMode;
	StartParams.bRequireHoldInput = false;
	StartParams.bRequireAbilityAuthWindow = false;
	StartParams.StunEffect = StunEffect;
	StartParams.GrabbedEffect = GrabbedEffect;

	const uint64 NewGrindSessionId = GrindComp->StartPreSampledPair(PrimaryMover, StartParams);
	if (NewGrindSessionId == 0)
	{
		UE_LOGF(LogWallDragSurfaceDrag, Warning, "UGameplayAbility_WallDragSurfaceDrag::OnStateEnter failed to start WallGrind pair.");
		UnbindWallGrindCallbacks();
		if (PendingCarrySessionId != 0)
		{
			WallDragMoverUtils::SendCarryEndEffects(PrimaryMover, TargetMover, PendingCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/false);
			PendingCarrySessionId = 0;
		}
		if (PrimaryMover->IsBackendAsync() && FallbackFlingStateTag.IsValid())
		{
			FWallDragFlingTransitionData FallbackData;
			FallbackData.bFromSurfaceDrag = true;
			FallbackData.SurfaceType = ActiveSurfaceType;
			FallbackData.WallSide = ActiveWallSide;
			FallbackData.ForwardOrTangent = CachedSurfaceTangent;
			FallbackData.SurfaceNormal = CachedSurfaceNormal;
			FallbackData.EndLocation = CachedSurfaceLocation;
			FallbackData.PairContactSessionId = ActivePairContactSessionId;

			FAbilityStateTransitionPayload FallbackPayload;
			FallbackPayload.TargetActor = Victim;
			FallbackPayload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(MoveTemp(FallbackData));
			TransitionToState(FallbackFlingStateTag, FallbackPayload);
		}
		return;
	}

	// 与贴面推进对齐到同一服务器物理帧结束抓持飞行并保留配对接触禁用，消除交接空窗与排斥突变。
	if (PendingCarrySessionId != 0)
	{
		WallDragMoverUtils::SendCarryEndEffects(PrimaryMover, TargetMover, PendingCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/false, GrindComp->GetScheduledStartFrame());
		PendingCarrySessionId = 0;
	}

	ActiveWallGrindSessionId = NewGrindSessionId;

	// 撞面瞬间触发反馈 Cue 与震屏（贴墙摩擦期间不开启特写镜头）。
	Session->TriggerGameplayCue(DragImpactCueTag, SurfaceData->ImpactPoint, SurfaceData->ImpactNormal);
	Session->PlayCameraShakeOnParticipants(DragStepCameraShakeTag, DragStepCameraShakeScale);

	UE_LOGF(LogWallDragSurfaceDrag, Log,
		"UGameplayAbility_WallDragSurfaceDrag::OnStateEnter started. GrindSessionId=%llu SurfaceType=%d WallSide=%d Points=%d EntrySpeed=%.1f",
		ActiveWallGrindSessionId, static_cast<int32>(ActiveSurfaceType), static_cast<int32>(ActiveWallSide),
		SurfaceData->TraceResult.SurfacePath.Num(), StartParams.EntrySpeed);
}

bool UGameplayAbility_WallDragSurfaceDrag::HandleTransitionRequested(const UAbilityStateTransition* Transition, FGameplayTag& InOutNextStateTag, FAbilityStateTransitionPayload& InOutPayload)
{
	// 攻方在按面摩擦期间松开技能键：优先请求 WallGrindAuthorityComponent 产出实时末端快照并由 GrindEnd 转换器完成流转。
	if (Cast<UAbilityTransition_InputRelease>(Transition) != nullptr)
	{
		if (ActiveWallGrindSessionId != 0)
		{
			if (UWallGrindAuthorityComponent* GrindComp = BoundWallGrindComp.Get(); IsValid(GrindComp))
			{
				GrindComp->StopActivePair(EWallGrindEndReason::ReleasedByAttacker);
				if (IsTransitioning() || !IsActive())
				{
					return false;
				}
			}
		}

		if (!InOutPayload.ExtraData.IsValid())
		{
			const UInteractionSessionComponent* Session = GetInteractionSession();
			const APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;

			FWallDragFlingTransitionData FlingData;
			FlingData.bFromSurfaceDrag = true;
			FlingData.SurfaceType = ActiveSurfaceType;
			FlingData.WallSide = ActiveWallSide;
			FlingData.ForwardOrTangent = CachedSurfaceTangent;
			FlingData.SurfaceNormal = CachedSurfaceNormal;
			FlingData.EndLocation = IsValid(Victim) ? Victim->GetActorLocation() : CachedSurfaceLocation;
			FlingData.PairContactSessionId = ActivePairContactSessionId;

			InOutPayload.TargetActor = const_cast<APawn*>(Victim);
			InOutPayload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(MoveTemp(FlingData));
		}
	}

	return true;
}

void UGameplayAbility_WallDragSurfaceDrag::OnStateExit(UInteractionSessionComponent* Session, const bool bWasCancelled, const bool bIsTransitioningOut)
{
	UnbindWallGrindCallbacks();

	if (ActiveWallGrindSessionId != 0)
	{
		const uint64 StoppingGrindId = ActiveWallGrindSessionId;
		ActiveWallGrindSessionId = 0;
		if (UWallGrindAuthorityComponent* GrindComp = UWallGrindAuthorityComponent::FindOrCreate(GetAvatarActorFromActorInfo());
			IsValid(GrindComp) && GrindComp->GetActiveSessionId() == StoppingGrindId)
		{
			GrindComp->StopActivePair(bIsTransitioningOut ? EWallGrindEndReason::ReleasedByAttacker : EWallGrindEndReason::CancelledByAuthority);
		}
	}

	if (UMoverContextualAnimSceneActorComponent* DragComp = ActiveDragSceneComp.Get())
	{
		if (DragComp->IsInActiveScene())
		{
			DragComp->ForceLeaveActiveScene();
		}
	}
	ActiveDragSceneComp.Reset();
	WallDragMoverUtils::ForceStopParticipantsCAS(GetAvatarActorFromActorInfo(), IsValid(Session) ? Session->GetVictim() : nullptr);

	if (!bIsTransitioningOut)
	{
		if (PendingCarrySessionId != 0)
		{
			WallDragMoverUtils::SendCarryEndEffects(AttackerMover.Get(), VictimMover.Get(), PendingCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/true);
			PendingCarrySessionId = 0;
		}
		WallDragMoverUtils::ClearPairContacts(AttackerMover.Get(), VictimMover.Get(), ActivePairContactSessionId);
	}

	ActivePairContactSessionId = 0;
	AttackerMover.Reset();
	VictimMover.Reset();

	Super::OnStateExit(Session, bWasCancelled, bIsTransitioningOut);
}

void UGameplayAbility_WallDragSurfaceDrag::HandleWallGrindStarted(const uint64 WallGrindSessionId, AActor* Target, const ESurfaceDragType SurfaceType)
{
	if (!IsActive() || IsTransitioning() || WallGrindSessionId == 0 || WallGrindSessionId != ActiveWallGrindSessionId)
	{
		return;
	}

	if (UInteractionSessionComponent* Session = GetInteractionSession())
	{
		Session->RemoveVictimStunEffect();
	}

	StartExternalTrajectoryDragCAS(WallGrindSessionId, SurfaceType);
}

void UGameplayAbility_WallDragSurfaceDrag::StartExternalTrajectoryDragCAS(const uint64 WallGrindSessionId, const ESurfaceDragType SurfaceType)
{
	const UInteractionSessionComponent* Session = GetInteractionSession();
	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	if (!IsValid(Attacker) || !IsValid(Victim))
	{
		return;
	}

	UContextualAnimSceneAsset* DragSceneAsset = ResolveDragLoopSceneAsset(SurfaceType, ActiveWallSide);
	if (!IsValid(DragSceneAsset))
	{
		return;
	}

	UMoverContextualAnimSceneActorComponent* AttackerSceneComp = Attacker->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	UMoverContextualAnimSceneActorComponent* VictimSceneComp = Victim->FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(AttackerSceneComp) || !IsValid(VictimSceneComp))
	{
		return;
	}

	FContextualAnimSceneBindings DragBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    DragSceneAsset,
		    FContextualAnimSceneBindingContext(Attacker),
		    FContextualAnimSceneBindingContext(Victim),
		    DragBindings)
	    || !DragBindings.IsValid() || DragBindings.Num() != 2)
	{
		UE_LOGF(LogWallDragSurfaceDrag, Warning,
			"UGameplayAbility_WallDragSurfaceDrag::StartExternalTrajectoryDragCAS failed to build bindings. Asset=%ls WallSide=%d",
			*GetNameSafe(DragSceneAsset), static_cast<int32>(ActiveWallSide));
		return;
	}

	if (AttackerSceneComp->StartExternalTrajectoryContextualAnimScene(
		    DragBindings, WallGrindSessionId, EContextualSceneExternalTrajectorySource::WallGrind))
	{
		ActiveDragSceneComp = AttackerSceneComp;
	}
}

void UGameplayAbility_WallDragSurfaceDrag::HandleWallGrindDistanceStep(AActor* Target, const FWallGrindDistanceStepSnapshot& Step)
{
	if (!IsActive() || IsTransitioning() || Step.SessionId == 0 || Step.SessionId != ActiveWallGrindSessionId)
	{
		return;
	}

	CachedSurfaceLocation = Step.SurfaceLocation;
	CachedSurfaceTangent = Step.Tangent;
	CachedSurfaceNormal = Step.SurfaceNormal;

	if (UInteractionSessionComponent* Session = GetInteractionSession())
	{
		if (DragTickEffect)
		{
			Session->ApplyEffectToVictim(DragTickEffect, /*bTrackAsVictimControl=*/false, this);
		}
		HandleSurfaceStepFeedbackAndDestruction(Step);
	}
}

void UGameplayAbility_WallDragSurfaceDrag::HandleSurfaceStepFeedbackAndDestruction(const FWallGrindDistanceStepSnapshot& Step) const
{
	const UWorld* World = GetWorld();
	const UInteractionSessionComponent* Session = GetInteractionSession();
	if (!World || !IsValid(Session))
	{
		return;
	}

	const FVector NormalDir = Step.SurfaceNormal.GetSafeNormal();
	const FVector TangentDir = Step.Tangent.GetSafeNormal();
	EPhysicalSurface DetectedSurface = SurfaceType_Default;

	if (!NormalDir.IsNearlyZero())
	{
		const double ProbeDist = static_cast<double>(DestructionConfig.DestructionProbeDistance);
		const FVector SweepStart = Step.SurfaceLocation + NormalDir * ProbeDist;
		const FVector SweepEnd = Step.SurfaceLocation - NormalDir * ProbeDist;

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragSurfaceStepProbe), /*bInTraceComplex=*/false);
		QueryParams.bReturnPhysicalMaterial = true;
		QueryParams.AddIgnoredActor(GetAvatarActorFromActorInfo());
		if (const AActor* Victim = Session->GetVictim())
		{
			QueryParams.AddIgnoredActor(Victim);
		}

		TArray<FHitResult> ProbeHits;
		World->SweepMultiByObjectType(
			ProbeHits,
			SweepStart,
			SweepEnd,
			FQuat::Identity,
			ObjectParams,
			FCollisionShape::MakeSphere(FMath::Max(DestructionConfig.DestructionProbeRadius, 10.0f)),
			QueryParams);

		const FVector BreakingVelocity = TangentDir * static_cast<double>(DestructionConfig.DestructionTangentVelocity)
			+ NormalDir * static_cast<double>(DestructionConfig.DestructionOutwardVelocity)
			+ FVector::UpVector * static_cast<double>(DestructionConfig.DestructionUpwardVelocity);

		for (const FHitResult& ProbeHit : ProbeHits)
		{
			if (DetectedSurface == SurfaceType_Default)
			{
				if (const UPhysicalMaterial* PhysMat = ProbeHit.PhysMaterial.Get())
				{
					DetectedSurface = UPhysicalMaterial::DetermineSurfaceType(PhysMat);
				}
			}

			if (!DestructionConfig.bEnableDestructionStrain)
			{
				continue;
			}

			UGeometryCollectionComponent* Collection = Cast<UGeometryCollectionComponent>(ProbeHit.GetComponent());
			if (!IsValid(Collection) || ProbeHit.Item == INDEX_NONE)
			{
				continue;
			}

			constexpr int32 PropagationDepth = 0;
			constexpr float PropagationFactor = 0.0f;
			Collection->ApplyExternalStrain(
				ProbeHit.Item,
				Step.SurfaceLocation,
				DestructionConfig.DestructionStrainRadius,
				PropagationDepth,
				PropagationFactor,
				DestructionConfig.DestructionExternalStrain);
			Collection->ApplyBreakingLinearVelocity(ProbeHit.Item, BreakingVelocity);
		}
	}

	Session->TriggerGameplayCue(ResolveScrapeCueTag(DetectedSurface), Step.SurfaceLocation, Step.SurfaceNormal);
	Session->PlayCameraShakeOnParticipants(DragStepCameraShakeTag, DragStepCameraShakeScale);
}

void UGameplayAbility_WallDragSurfaceDrag::UnbindWallGrindCallbacks()
{
	if (UWallGrindAuthorityComponent* GrindComp = BoundWallGrindComp.Get())
	{
		if (WallGrindStartedHandle.IsValid())
		{
			GrindComp->OnPairStarted.Remove(WallGrindStartedHandle);
		}
		if (WallGrindStepHandle.IsValid())
		{
			GrindComp->OnPairDistanceStep.Remove(WallGrindStepHandle);
		}
	}
	WallGrindStartedHandle.Reset();
	WallGrindStepHandle.Reset();
	BoundWallGrindComp.Reset();
}
