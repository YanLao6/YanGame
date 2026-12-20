#include "WallDrag/States/GameplayAbility_WallDragCarry.h"

#include "Abilities/StateMachine/AbilityStateTransition.h"
#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "ContextualAnimSceneAsset.h"
#include "ContextualAnimTypes.h"
#include "ContextualAnimUtilities.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Hero/YanHealthComponent.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "Throw/MoverContextualAnimSceneActorComponent.h"
#include "WallDrag/States/WallDragStateTypes.h"
#include "WallDrag/States/WallDragTransitions.h"
#include "WallDrag/WallDragGameplayTags.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_WallDragCarry)

DEFINE_LOG_CATEGORY_STATIC(LogWallDragCarry, Log, All);

namespace
{
	FVector ClampDirectionPitch(const FVector& Direction, const float MaxPitchDegrees)
	{
		const FVector UnitDir = Direction.GetSafeNormal();
		if (UnitDir.IsNearlyZero())
		{
			return FVector::ForwardVector;
		}

		FRotator Rot = UnitDir.Rotation();
		Rot.Pitch = FMath::Clamp(Rot.Pitch, -MaxPitchDegrees, MaxPitchDegrees);
		Rot.Roll = 0.0;
		return Rot.Vector().GetSafeNormal();
	}

	FVector ResolveInitialCarryDirection(const APawn& Attacker, const float MaxPitchDegrees)
	{
		FVector RawDir = Attacker.GetActorForwardVector();
		if (Attacker.IsLocallyControlled() && Attacker.GetController() != nullptr)
		{
			const FVector ControlDir = Attacker.GetControlRotation().Vector();
			if (!ControlDir.IsNearlyZero())
			{
				RawDir = ControlDir;
			}
		}
		else if (const UMoverComponent* MoverComp = Attacker.FindComponentByClass<UMoverComponent>())
		{
			if (const FCharacterDefaultInputs* CharInputs = MoverComp->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>())
			{
				const FVector MoverControlDir = CharInputs->ControlRotation.Vector();
				if (!MoverControlDir.IsNearlyZero())
				{
					RawDir = MoverControlDir;
				}
			}
		}
		return ClampDirectionPitch(RawDir, MaxPitchDegrees);
	}

	bool IsCarryParticipantDeadOrInvalid(const AActor* Actor)
	{
		if (!IsValid(Actor))
		{
			return true;
		}
		const UYanHealthComponent* HealthComp = UYanHealthComponent::FindHealthComponent(Actor);
		return IsValid(HealthComp) && HealthComp->IsDeadOrDying();
	}

	FCollisionObjectQueryParams MakeCarryAnchorObjectParams(const bool bIncludeDestructible)
	{
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		if (bIncludeDestructible)
		{
			ObjectParams.AddObjectTypesToQuery(ECC_Destructible);
		}
		return ObjectParams;
	}

	FVector PredictAttackerLocationWithSlide(
		const UWorld* World,
		const APawn& Attacker,
		const APawn& Victim,
		const FVector& StartLocation,
		const FVector& InitialVelocity,
		const double LeadSeconds,
		const bool bIncludeDestructible,
		FVector& OutSlidVelocity)
	{
		OutSlidVelocity = InitialVelocity;
		if (LeadSeconds <= UE_SMALL_NUMBER || InitialVelocity.IsNearlyZero())
		{
			return StartLocation;
		}

		const FVector DesiredEnd = StartLocation + InitialVelocity * LeadSeconds;
		if (!World)
		{
			return DesiredEnd;
		}

		float AttackerRadius = 34.0f;
		float AttackerHalfHeight = 90.0f;
		WallDragMoverUtils::GetPawnCapsuleDimensions(Attacker, AttackerRadius, AttackerHalfHeight);

		const FCollisionObjectQueryParams ObjectParams = MakeCarryAnchorObjectParams(bIncludeDestructible);
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragCarryPathPredict), /*bInTraceComplex=*/false);
		QueryParams.AddIgnoredActor(&Attacker);
		QueryParams.AddIgnoredActor(&Victim);

		const FCollisionShape AttackerCapsule = FCollisionShape::MakeCapsule(
			FMath::Max(AttackerRadius, 18.0f),
			FMath::Max(AttackerHalfHeight, AttackerRadius + 1.0f));

		FHitResult FirstHit;
		if (!World->SweepSingleByObjectType(FirstHit, StartLocation, DesiredEnd, FQuat::Identity, ObjectParams, AttackerCapsule, QueryParams)
		    || (!FirstHit.bBlockingHit && !FirstHit.bStartPenetrating))
		{
			return DesiredEnd;
		}

		const FVector FirstNormal = FirstHit.ImpactNormal.GetSafeNormal();
		const FVector SlideStart = FirstHit.bStartPenetrating
			? StartLocation
			: (FirstHit.Location + FirstNormal * 2.0);
		if (!FirstNormal.IsNearlyZero())
		{
			const double IntoSurfaceSpeed = FVector::DotProduct(OutSlidVelocity, FirstNormal);
			if (IntoSurfaceSpeed < 0.0)
			{
				OutSlidVelocity -= FirstNormal * IntoSurfaceSpeed;
			}
		}

		const double RemainingSeconds = FirstHit.bStartPenetrating
			? LeadSeconds
			: (LeadSeconds * FMath::Clamp(1.0 - static_cast<double>(FirstHit.Time), 0.0, 1.0));
		if (RemainingSeconds <= UE_SMALL_NUMBER || OutSlidVelocity.IsNearlyZero())
		{
			return SlideStart;
		}

		const FVector SlideEnd = SlideStart + OutSlidVelocity * RemainingSeconds;
		FHitResult SecondHit;
		if (World->SweepSingleByObjectType(SecondHit, SlideStart, SlideEnd, FQuat::Identity, ObjectParams, AttackerCapsule, QueryParams)
		    && (SecondHit.bBlockingHit || SecondHit.bStartPenetrating))
		{
			const FVector SecondNormal = SecondHit.ImpactNormal.GetSafeNormal();
			if (!SecondNormal.IsNearlyZero())
			{
				const double IntoSecondSpeed = FVector::DotProduct(OutSlidVelocity, SecondNormal);
				if (IntoSecondSpeed < 0.0)
				{
					OutSlidVelocity -= SecondNormal * IntoSecondSpeed;
				}
			}
			return SecondHit.bStartPenetrating ? SlideStart : (SecondHit.Location + SecondNormal * 2.0);
		}

		return SlideEnd;
	}
}

UGameplayAbility_WallDragCarry::UGameplayAbility_WallDragCarry(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	RegisterDefaultStateTrigger(WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Carry);
	CarryParams.CarrySpeed = 2800.0f;
	CarryParams.VictimFollowMaxSpeed = 4800.0f;

	UWallDragTransition_SurfaceHit* SurfaceHitTransition = CreateDefaultSubobject<UWallDragTransition_SurfaceHit>(TEXT("SurfaceHitTransition"));
	UAbilityTransition_InputRelease* InputReleaseTransition = CreateDefaultSubobject<UAbilityTransition_InputRelease>(TEXT("InputReleaseTransition"));
	InputReleaseTransition->NextStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling;

	UAbilityTransition_Timeout* TimeoutTransition = CreateDefaultSubobject<UAbilityTransition_Timeout>(TEXT("TimeoutTransition"));
	TimeoutTransition->DurationSeconds = CarryParams.MaxCarryDurationSeconds;
	TimeoutTransition->NextStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling;

	Transitions.Add(SurfaceHitTransition);
	Transitions.Add(InputReleaseTransition);
	Transitions.Add(TimeoutTransition);
}

void UGameplayAbility_WallDragCarry::OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload)
{
	Super::OnStateEnter(Session, Payload);

	ActiveCarrySessionId = 0;
	ActivePairContactSessionId = 0;
	CarryUpdateSequence = 0;
	LastAnchorRefreshWorldTime = 0.0;
	PendingTransitionNextTag = FGameplayTag();
	ActiveCarrySceneComp.Reset();

	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	UWorld* World = GetWorld();
	if (!World || !IsValid(Attacker) || !IsValid(Victim))
	{
		if (IsValid(Session))
		{
			Session->AbortSession(TEXT("CarryEnterMissingParticipants"));
		}
		return;
	}

	UMoverComponent* PrimaryMover = Attacker->FindComponentByClass<UMoverComponent>();
	UMoverComponent* TargetMover = Victim->FindComponentByClass<UMoverComponent>();
	if (!IsValid(PrimaryMover) || !IsValid(TargetMover))
	{
		UE_LOGF(LogWallDragCarry, Warning,
			"UGameplayAbility_WallDragCarry::OnStateEnter failed: missing UMoverComponent. Attacker=%ls Victim=%ls",
			*GetNameSafe(Attacker), *GetNameSafe(Victim));
		Session->AbortSession(TEXT("CarryMissingMover"));
		return;
	}

	AttackerMover = PrimaryMover;
	VictimMover = TargetMover;
	ActiveCarrySessionId = WallDragMoverUtils::AllocateWallDragMoverSessionId();
	ActivePairContactSessionId = ActiveCarrySessionId;
	CarryUpdateSequence = 1;

	int32 SyncFrame = INDEX_NONE;
	double StepMs = 0.0;
	UE::YanMover::WallDrag::ComputeSynchronizedStartFrame(World, Attacker, Victim, SyncFrame, StepMs);

	CurrentCarryDirection = ResolveInitialCarryDirection(*Attacker, CarryParams.MaxPitchDegrees);

	// 补偿 SyncFrame 生效前攻方的既有移速（如冲刺起手），避免首帧锚点落在攻方身后。
	const bool bNetworked = Attacker->GetNetMode() != NM_Standalone;
	const double SyncLeadSeconds = bNetworked
		? static_cast<double>(FMath::Max(
			UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(Attacker),
			UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(Victim)))
		: 0.0;
	FVector UnusedPreCarryVel = FVector::ZeroVector;
	const FVector PredictedStartAttackerLoc = PredictAttackerLocationWithSlide(
		World,
		*Attacker,
		*Victim,
		Attacker->GetActorLocation(),
		Attacker->GetVelocity(),
		SyncLeadSeconds,
		bIncludeDestructibleForAnchorClamp,
		UnusedPreCarryVel);

	// 预探首步滑行速度，确保贴地低头起手时初始锚点速度同步消除入地分量。
	FVector InitialCarryVelocity = CurrentCarryDirection * static_cast<double>(CarryParams.CarrySpeed);
	if (InitialCarryVelocity.Z < 0.0)
	{
		PredictAttackerLocationWithSlide(
			World,
			*Attacker,
			*Victim,
			PredictedStartAttackerLoc,
			InitialCarryVelocity,
			0.05,
			bIncludeDestructibleForAnchorClamp,
			InitialCarryVelocity);
	}

	FVector InitialAnchorLocation = FVector::ZeroVector;
	FVector InitialAnchorVelocity = InitialCarryVelocity;
	FVector InitialForwardDir = CurrentCarryDirection;
	ComputePredictedCarryAnchor(
		World,
		*Attacker,
		*Victim,
		PredictedStartAttackerLoc,
		CurrentCarryDirection,
		InitialCarryVelocity,
		/*SchedulingDelaySeconds=*/0.0,
		CarryVictimForwardOffset,
		CarryVictimLateralOffset,
		CarryVictimVerticalOffset,
		bIncludeDestructibleForAnchorClamp,
		InitialAnchorLocation,
		InitialAnchorVelocity,
		InitialForwardDir);

	float MaxTimeoutDuration = CarryParams.MaxCarryDurationSeconds;
	for (const TObjectPtr<UAbilityStateTransition>& Transition : Transitions)
	{
		if (const UAbilityTransition_Timeout* Timeout = Cast<UAbilityTransition_Timeout>(Transition))
		{
			MaxTimeoutDuration = FMath::Max(MaxTimeoutDuration, Timeout->DurationSeconds);
		}
	}

	// 仿真层的 ExpirationSimTimeMs 预留网络调度冗余，避免物理线程早于权威端 Timeout 转换器退出 Carry 模式；
	// 同时保底守方追踪速度高于攻方飞行速率，避免高 CarrySpeed 下攻方反超守方。
	constexpr float CarrySimulationSafetySlackSeconds = 1.5f;
	FWallDragCarryParams SimCarryParams = CarryParams;
	SimCarryParams.MaxCarryDurationSeconds = MaxTimeoutDuration + CarrySimulationSafetySlackSeconds;
	SimCarryParams.VictimFollowMaxSpeed = FMath::Max(SimCarryParams.VictimFollowMaxSpeed, SimCarryParams.CarrySpeed * 1.6f);
	SimCarryParams.VictimForwardOffset = CarryVictimForwardOffset;
	SimCarryParams.VictimLateralOffset = CarryVictimLateralOffset;
	SimCarryParams.VictimVerticalOffset = CarryVictimVerticalOffset;
	SimCarryParams.VictimYawOffsetFromDirection = CarryVictimYawOffsetFromDirection;

	FWallDragCarryControlEffect AttackerEffect;
	AttackerEffect.SessionId = ActiveCarrySessionId;
	AttackerEffect.Role = EWallDragCarryRole::Attacker;
	AttackerEffect.UpdateSequence = CarryUpdateSequence;
	AttackerEffect.StartFrame = SyncFrame;
	AttackerEffect.InitialDirection = CurrentCarryDirection;
	AttackerEffect.Params = SimCarryParams;

	FWallDragCarryControlEffect VictimEffect;
	VictimEffect.SessionId = ActiveCarrySessionId;
	VictimEffect.Role = EWallDragCarryRole::Victim;
	VictimEffect.UpdateSequence = CarryUpdateSequence;
	VictimEffect.StartFrame = SyncFrame;
	VictimEffect.InitialDirection = CurrentCarryDirection;
	VictimEffect.TargetAnchorLocation = InitialAnchorLocation;
	VictimEffect.TargetAnchorVelocity = InitialAnchorVelocity;
	VictimEffect.TargetFacingYaw = static_cast<float>(FRotator::NormalizeAxis(
		InitialForwardDir.Rotation().Yaw + static_cast<double>(CarryVictimYawOffsetFromDirection)));
	VictimEffect.Params = SimCarryParams;

	const bool bAttackerQueued = UE::YanMover::WallDrag::SubmitCarryControlEffect(*PrimaryMover, AttackerEffect, SyncFrame);
	const bool bVictimQueued = UE::YanMover::WallDrag::SubmitCarryControlEffect(*TargetMover, VictimEffect, SyncFrame);
	if (!bAttackerQueued || !bVictimQueued)
	{
		UE_LOGF(LogWallDragCarry, Warning,
			"UGameplayAbility_WallDragCarry::OnStateEnter failed to submit Carry effects. AttackerQueued=%d VictimQueued=%d",
			bAttackerQueued ? 1 : 0, bVictimQueued ? 1 : 0);
		WallDragMoverUtils::SendCarryEndEffects(PrimaryMover, TargetMover, ActiveCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/true);
		ActiveCarrySessionId = 0;
		ActivePairContactSessionId = 0;
		Session->AbortSession(TEXT("CarrySubmitFailed"));
		return;
	}

	LastAnchorRefreshWorldTime = World->GetTimeSeconds();
	StartCarryExternalTrajectoryCAS(*Attacker, *Victim);

	UE_LOGF(LogWallDragCarry, Log,
		"UGameplayAbility_WallDragCarry::OnStateEnter started. CarrySessionId=%llu Attacker=%ls Victim=%ls SyncFrame=%d Dir=(%.2f,%.2f,%.2f)",
		ActiveCarrySessionId, *GetNameSafe(Attacker), *GetNameSafe(Victim), SyncFrame,
		CurrentCarryDirection.X, CurrentCarryDirection.Y, CurrentCarryDirection.Z);
}

void UGameplayAbility_WallDragCarry::OnStateTick(UInteractionSessionComponent* Session, const float DeltaTime)
{
	const UWorld* World = GetWorld();
	APawn* Attacker = Cast<APawn>(GetAvatarActorFromActorInfo());
	APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;
	if (!World || !IsValid(Attacker) || !IsValid(Victim)
	    || IsCarryParticipantDeadOrInvalid(Attacker) || IsCarryParticipantDeadOrInvalid(Victim))
	{
		if (IsValid(Session))
		{
			Session->AbortSession(TEXT("CarryParticipantInvalid"));
		}
		return;
	}

	// 若守方在抓持飞行阶段眩晕已结束且触发挣脱输入，立即异常中止会话（不进入 Fling）。
	if (const UMoverComponent* TargetMover = VictimMover.Get(); IsValid(TargetMover))
	{
		const FYanCharacterInputs* VictimInputs = TargetMover->GetLastInputCmd().InputCollection.FindDataByType<FYanCharacterInputs>();
		if (VictimInputs && VictimInputs->bWantsToBreakFree && !Session->IsVictimStillStunned())
		{
			Session->AbortSession(TEXT("VictimBrokeFreeDuringCarry"));
			return;
		}
	}

	const FVector AttackerVelocity = Attacker->GetVelocity();
	if (AttackerVelocity.SizeSquared() > 100.0)
	{
		CurrentCarryDirection = AttackerVelocity.GetSafeNormal();
	}

	const double Now = World->GetTimeSeconds();
	if ((Now - LastAnchorRefreshWorldTime) >= static_cast<double>(CarryAnchorRefreshIntervalSeconds))
	{
		const bool bAttackerCarryingInSim = IsValid(AttackerMover.Get())
			&& AttackerMover->HasGameplayTag(Mover_IsWallDragCarrying, true);
		if (bAttackerCarryingInSim && AttackerVelocity.SizeSquared() > 100.0)
		{
			LastAnchorRefreshWorldTime = Now;
			RefreshVictimCarryAnchor(*Attacker, *Victim, CurrentCarryDirection, AttackerVelocity);
		}
	}
}

bool UGameplayAbility_WallDragCarry::HandleTransitionRequested(const UAbilityStateTransition* Transition, FGameplayTag& InOutNextStateTag, FAbilityStateTransitionPayload& InOutPayload)
{
	PendingTransitionNextTag = InOutNextStateTag;

	if (InOutNextStateTag == WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling && !InOutPayload.ExtraData.IsValid())
	{
		const UInteractionSessionComponent* Session = GetInteractionSession();
		const APawn* Victim = IsValid(Session) ? Session->GetVictimPawn() : nullptr;

		FWallDragFlingTransitionData AirFlingData;
		AirFlingData.bFromSurfaceDrag = false;
		AirFlingData.SurfaceType = ESurfaceDragType::Wall;
		AirFlingData.WallSide = EWallDragWallSide::LeftWall;
		AirFlingData.ForwardOrTangent = CurrentCarryDirection;
		AirFlingData.SurfaceNormal = FVector::UpVector;
		AirFlingData.EndLocation = IsValid(Victim) ? Victim->GetActorLocation() : FVector::ZeroVector;
		AirFlingData.CarrySessionId = ActiveCarrySessionId;
		AirFlingData.PairContactSessionId = ActivePairContactSessionId;
		AirFlingData.CarryUpdateSequence = CarryUpdateSequence;

		InOutPayload.TargetActor = const_cast<APawn*>(Victim);
		InOutPayload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(MoveTemp(AirFlingData));
	}

	return true;
}

void UGameplayAbility_WallDragCarry::OnStateExit(UInteractionSessionComponent* Session, const bool bWasCancelled, const bool bIsTransitioningOut)
{
	AActor* Attacker = GetAvatarActorFromActorInfo();
	AActor* Victim = IsValid(Session) ? Session->GetVictim() : nullptr;

	StopCarryCAS(Attacker, Victim);

	if (!bIsTransitioningOut)
	{
		WallDragMoverUtils::SendCarryEndEffects(AttackerMover.Get(), VictimMover.Get(), ActiveCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/true);
		WallDragMoverUtils::ClearPairContacts(AttackerMover.Get(), VictimMover.Get(), ActivePairContactSessionId);
	}
	else if (PendingTransitionNextTag == WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling)
	{
		// 转入 Fling 时先终止 Carry 飞行，同时保留配对胶囊禁用直到甩飞释放完成分离窗口。
		WallDragMoverUtils::SendCarryEndEffects(AttackerMover.Get(), VictimMover.Get(), ActiveCarrySessionId, CarryUpdateSequence, /*bClearPairContact=*/false);
	}

	ActiveCarrySessionId = 0;
	ActivePairContactSessionId = 0;
	PendingTransitionNextTag = FGameplayTag();
	AttackerMover.Reset();
	VictimMover.Reset();

	Super::OnStateExit(Session, bWasCancelled, bIsTransitioningOut);
}

void UGameplayAbility_WallDragCarry::ComputePredictedCarryAnchor(
	const UWorld* World,
	const APawn& Attacker,
	const APawn& Victim,
	const FVector& StartAttackerLocation,
	const FVector& CarryDir,
	const FVector& EffectiveCarryVelocity,
	const double SchedulingDelaySeconds,
	const float ForwardOffset,
	const float LateralOffset,
	const float VerticalOffset,
	const bool bIncludeDestructible,
	FVector& OutAnchorLocation,
	FVector& OutAnchorVelocity,
	FVector& OutForwardDir)
{
	const FVector SafeDir = CarryDir.GetSafeNormal().IsNearlyZero() ? FVector::ForwardVector : CarryDir.GetSafeNormal();

	FVector SlidVelocity = EffectiveCarryVelocity;
	const FVector PredictedAttackerLoc = PredictAttackerLocationWithSlide(
		World,
		Attacker,
		Victim,
		StartAttackerLocation,
		EffectiveCarryVelocity,
		SchedulingDelaySeconds,
		bIncludeDestructible,
		SlidVelocity);

	OutForwardDir = (SlidVelocity.SizeSquared() > 100.0) ? SlidVelocity.GetSafeNormal() : SafeDir;
	const FVector HorizForward = OutForwardDir.GetSafeNormal2D().IsNearlyZero()
		? SafeDir.GetSafeNormal2D()
		: OutForwardDir.GetSafeNormal2D();
	const FVector RightDir = HorizForward.IsNearlyZero()
		? FVector::RightVector
		: FVector::CrossProduct(FVector::UpVector, HorizForward).GetSafeNormal();

	FVector AnchorLocation = PredictedAttackerLoc
		+ OutForwardDir * static_cast<double>(ForwardOffset)
		+ RightDir * static_cast<double>(LateralOffset)
		+ FVector::UpVector * static_cast<double>(VerticalOffset);
	FVector AnchorVelocity = SlidVelocity;

	// 仅对 PredictedAttackerLoc -> AnchorLocation 的短距离守方偏移段做防穿模球扫，避免截断整个前瞻飞行路径。
	if (World && !AnchorLocation.Equals(PredictedAttackerLoc, 1.0))
	{
		float VictimRadius = 34.0f;
		float VictimHalfHeight = 90.0f;
		WallDragMoverUtils::GetPawnCapsuleDimensions(Victim, VictimRadius, VictimHalfHeight);

		const FCollisionObjectQueryParams ObjectParams = MakeCarryAnchorObjectParams(bIncludeDestructible);
		FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragCarryAnchorClamp), /*bInTraceComplex=*/false);
		QueryParams.AddIgnoredActor(&Attacker);
		QueryParams.AddIgnoredActor(&Victim);

		FHitResult AnchorHit;
		if (World->SweepSingleByObjectType(AnchorHit,
		                                   PredictedAttackerLoc,
		                                   AnchorLocation,
		                                   FQuat::Identity,
		                                   ObjectParams,
		                                   FCollisionShape::MakeSphere(FMath::Max(VictimRadius + 4.0f, 18.0f)),
		                                   QueryParams)
		    && AnchorHit.bBlockingHit)
		{
			const FVector HitNormal = AnchorHit.ImpactNormal.GetSafeNormal();
			if (!AnchorHit.bStartPenetrating && !HitNormal.IsNearlyZero())
			{
				AnchorLocation = AnchorHit.Location + HitNormal * 2.0;
			}
			const double IntoWallSpeed = FVector::DotProduct(AnchorVelocity, HitNormal);
			if (IntoWallSpeed < 0.0)
			{
				AnchorVelocity -= HitNormal * IntoWallSpeed;
			}
		}
	}

	OutAnchorLocation = AnchorLocation;
	OutAnchorVelocity = AnchorVelocity;
}

void UGameplayAbility_WallDragCarry::RefreshVictimCarryAnchor(const APawn& Attacker, const APawn& Victim, const FVector& CarryDir, const FVector& CarryVelocity)
{
	UMoverComponent* TargetMover = VictimMover.Get();
	if (!IsValid(TargetMover) || ActiveCarrySessionId == 0)
	{
		return;
	}

	const bool bNetworked = Attacker.GetNetMode() != NM_Standalone;
	constexpr double NetLeadCompensationSeconds = 0.016;
	const double SchedulingDelaySeconds = bNetworked
		? (static_cast<double>(UE::YanMover::ContextualScene::GetEventSchedulingDelaySeconds(&Victim)) + NetLeadCompensationSeconds)
		: 0.0;

	FVector EffectiveCarryVel = CarryVelocity;
	if (FMath::Abs(CarryDir.Z) < 0.05 && EffectiveCarryVel.Z > 0.0)
	{
		EffectiveCarryVel.Z = 0.0;
	}

	FVector AnchorLocation = FVector::ZeroVector;
	FVector AnchorVelocity = EffectiveCarryVel;
	FVector EffectiveForwardDir = CarryDir;
	ComputePredictedCarryAnchor(
		GetWorld(),
		Attacker,
		Victim,
		Attacker.GetActorLocation(),
		CarryDir,
		EffectiveCarryVel,
		SchedulingDelaySeconds,
		CarryVictimForwardOffset,
		CarryVictimLateralOffset,
		CarryVictimVerticalOffset,
		bIncludeDestructibleForAnchorClamp,
		AnchorLocation,
		AnchorVelocity,
		EffectiveForwardDir);

	FWallDragCarryParams RefreshParams = CarryParams;
	RefreshParams.VictimFollowMaxSpeed = FMath::Max(RefreshParams.VictimFollowMaxSpeed, RefreshParams.CarrySpeed * 1.6f);
	RefreshParams.VictimForwardOffset = CarryVictimForwardOffset;
	RefreshParams.VictimLateralOffset = CarryVictimLateralOffset;
	RefreshParams.VictimVerticalOffset = CarryVictimVerticalOffset;
	RefreshParams.VictimYawOffsetFromDirection = CarryVictimYawOffsetFromDirection;

	FWallDragCarryControlEffect RefreshEffect;
	RefreshEffect.SessionId = ActiveCarrySessionId;
	RefreshEffect.Role = EWallDragCarryRole::Victim;
	RefreshEffect.UpdateSequence = ++CarryUpdateSequence;
	RefreshEffect.InitialDirection = EffectiveForwardDir;
	RefreshEffect.TargetAnchorLocation = AnchorLocation;
	RefreshEffect.TargetAnchorVelocity = AnchorVelocity;
	RefreshEffect.TargetFacingYaw = static_cast<float>(FRotator::NormalizeAxis(
		EffectiveForwardDir.Rotation().Yaw + static_cast<double>(CarryVictimYawOffsetFromDirection)));
	RefreshEffect.Params = RefreshParams;

	UE::YanMover::WallDrag::SubmitCarryControlEffect(*TargetMover, RefreshEffect);
}

void UGameplayAbility_WallDragCarry::StartCarryExternalTrajectoryCAS(APawn& Attacker, APawn& Victim)
{
	if (!IsValid(CarryLoopSceneAsset) || ActiveCarrySessionId == 0)
	{
		return;
	}

	UMoverContextualAnimSceneActorComponent* AttackerSceneComp = Attacker.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	UMoverContextualAnimSceneActorComponent* VictimSceneComp = Victim.FindComponentByClass<UMoverContextualAnimSceneActorComponent>();
	if (!IsValid(AttackerSceneComp) || !IsValid(VictimSceneComp))
	{
		return;
	}

	FContextualAnimSceneBindings CarryBindings;
	if (!UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(
		    CarryLoopSceneAsset,
		    FContextualAnimSceneBindingContext(&Attacker),
		    FContextualAnimSceneBindingContext(&Victim),
		    CarryBindings)
	    || !CarryBindings.IsValid() || CarryBindings.Num() != 2)
	{
		UE_LOGF(LogWallDragCarry, Warning,
			"UGameplayAbility_WallDragCarry::StartCarryExternalTrajectoryCAS failed to build bindings. Asset=%ls",
			*GetNameSafe(CarryLoopSceneAsset));
		return;
	}

	if (AttackerSceneComp->StartExternalTrajectoryContextualAnimScene(
		    CarryBindings, ActiveCarrySessionId, EContextualSceneExternalTrajectorySource::WallDragCarry))
	{
		ActiveCarrySceneComp = AttackerSceneComp;
	}
}

void UGameplayAbility_WallDragCarry::StopCarryCAS(AActor* Attacker, AActor* Victim)
{
	if (UMoverContextualAnimSceneActorComponent* CarryComp = ActiveCarrySceneComp.Get())
	{
		if (CarryComp->IsInActiveScene())
		{
			CarryComp->ForceLeaveActiveScene();
		}
	}
	ActiveCarrySceneComp.Reset();
	WallDragMoverUtils::ForceStopParticipantsCAS(Attacker, Victim);
}
