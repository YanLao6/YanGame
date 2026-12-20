#include "WallDrag/States/WallDragTransitions.h"

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "Abilities/StateMachine/InteractionSessionComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanWallGrindPath.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "WallDrag/States/GameplayAbility_WallDragCarry.h"
#include "WallDrag/States/GameplayAbility_WallDragSurfaceDrag.h"
#include "WallDrag/WallDragGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragTransitions)

DEFINE_LOG_CATEGORY_STATIC(LogWallDragTransitions, Log, All);

namespace
{
	constexpr double MinGroundTransitionPathLength = 80.0;

	FVector ResolveFallbackSlideDirection(const APawn& Attacker, const UMoverComponent* AttackerMover, const FVector& SurfaceNormal, const FVector& CarryDir)
	{
		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		const bool bIsWallSurface = FMath::Abs(UnitNormal.Z) <= 0.65;
		const FVector RightAxis = FVector::CrossProduct(FVector::UpVector, UnitNormal).GetSafeNormal();

		if (IsValid(AttackerMover) && !UnitNormal.IsNearlyZero())
		{
			if (const FCharacterDefaultInputs* DefaultInputs = AttackerMover->GetLastInputCmd().InputCollection.FindDataByType<FCharacterDefaultInputs>())
			{
				const FVector MoveInput = DefaultInputs->GetMoveInput();
				if (MoveInput.SizeSquared() > 0.04)
				{
					const FVector ProjectedInput = FVector::VectorPlaneProject(MoveInput, UnitNormal).GetSafeNormal();
					if (!ProjectedInput.IsNearlyZero() && (!bIsWallSurface || ProjectedInput.Size2D() >= 0.35))
					{
						return ProjectedInput;
					}
				}
			}
		}

		if (!UnitNormal.IsNearlyZero())
		{
			if (bIsWallSurface && !RightAxis.IsNearlyZero())
			{
				const FVector CarryHoriz = CarryDir.GetSafeNormal2D();
				if (!CarryHoriz.IsNearlyZero())
				{
					const double AlongWallDot = FVector::DotProduct(CarryHoriz, RightAxis);
					if (FMath::Abs(AlongWallDot) >= 0.25)
					{
						return RightAxis * (AlongWallDot >= 0.0 ? 1.0 : -1.0);
					}
				}
			}
			else
			{
				const FVector ProjectedCarry = FVector::VectorPlaneProject(CarryDir, UnitNormal).GetSafeNormal();
				if (!ProjectedCarry.IsNearlyZero())
				{
					return ProjectedCarry;
				}
			}
		}

		if (!RightAxis.IsNearlyZero())
		{
			const FVector AttackerRight = Attacker.GetActorRightVector().GetSafeNormal2D();
			const double Sign = (!AttackerRight.IsNearlyZero() && FVector::DotProduct(RightAxis, AttackerRight) < 0.0) ? -1.0 : 1.0;
			return RightAxis * Sign;
		}

		return FVector::ForwardVector;
	}
}

UWallDragTransition_SurfaceHit::UWallDragTransition_SurfaceHit()
{
	WallDragStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_WallDrag;
	GroundDragStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_GroundDrag;
	FlingStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling;
	SurfaceTraceParams.MaxDistance = 4800.0f;
}

bool UWallDragTransition_SurfaceHit::ProbeCarrySurfaceHit(const UWorld& World, const APawn& Attacker, const APawn& Victim, const FVector& CarryDir, const float CarryVictimForwardOffset, FHitResult& OutHit) const
{
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
	if (SurfaceTraceParams.bIncludeDestructible)
	{
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(WallDragCarrySurfaceProbe), /*bInTraceComplex=*/false);
	QueryParams.AddIgnoredActor(&Attacker);
	QueryParams.AddIgnoredActor(&Victim);
	QueryParams.bReturnPhysicalMaterial = true;

	const FCollisionShape ProbeShape = FCollisionShape::MakeSphere(FMath::Max(CarryProbeSphereRadius, 8.0f));
	const double LookAhead = static_cast<double>(CarryProbeLookAheadDistance);

	const FVector AttackerStart = Attacker.GetActorLocation();
	const FVector VictimStart = Victim.GetActorLocation();
	const double MaxConvergedDist = static_cast<double>(CarryVictimForwardOffset) + 120.0;
	if (FVector::DistSquared(AttackerStart, VictimStart) <= FMath::Square(MaxConvergedDist))
	{
		const FVector VictimEnd = VictimStart + CarryDir * LookAhead;
		if (World.SweepSingleByObjectType(OutHit, VictimStart, VictimEnd, FQuat::Identity, ObjectParams, ProbeShape, QueryParams)
		    && OutHit.bBlockingHit)
		{
			return true;
		}
	}

	const FVector AttackerEnd = AttackerStart + CarryDir * (LookAhead + static_cast<double>(CarryVictimForwardOffset));
	return World.SweepSingleByObjectType(OutHit, AttackerStart, AttackerEnd, FQuat::Identity, ObjectParams, ProbeShape, QueryParams)
		&& OutHit.bBlockingHit;
}

FAbilityStateTransitionResult UWallDragTransition_SurfaceHit::Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, const float DeltaTime)
{
	const UGameplayAbility_WallDragCarry* CarryState = Cast<UGameplayAbility_WallDragCarry>(OwnerState);
	if (!IsValid(CarryState) || !IsValid(Session))
	{
		return FAbilityStateTransitionResult::NoTransition();
	}

	const UWorld* World = Session->GetWorld();
	const APawn* Attacker = Cast<APawn>(Session->GetOwner());
	APawn* Victim = Session->GetVictimPawn();
	if (!World || !IsValid(Attacker) || !IsValid(Victim))
	{
		return FAbilityStateTransitionResult::NoTransition();
	}

	const FVector CarryDir = CarryState->GetCurrentCarryDirection();
	FHitResult SurfaceHit;
	if (!ProbeCarrySurfaceHit(*World, *Attacker, *Victim, CarryDir, CarryState->GetCarryVictimForwardOffset(), SurfaceHit))
	{
		return FAbilityStateTransitionResult::NoTransition();
	}

	float VictimRadius = 34.0f;
	float VictimHalfHeight = 90.0f;
	WallDragMoverUtils::GetPawnCapsuleDimensions(*Victim, VictimRadius, VictimHalfHeight);

	FWallDragSurfaceTraceParams TraceParams = SurfaceTraceParams;
	TraceParams.CapsuleRadius = VictimRadius;
	TraceParams.CapsuleHalfHeight = VictimHalfHeight;
	TraceParams.Deceleration = DragDeceleration;
	TraceParams.MinEntrySpeed = MinDragEntrySpeed;

	const UMoverComponent* AttackerMover = Attacker->FindComponentByClass<UMoverComponent>();
	const FVector AttackerVelocity = Attacker->GetVelocity();
	const double EffectiveSpeed = FMath::Max(AttackerVelocity.Size(), static_cast<double>(MinDragEntrySpeed));
	const FVector MoveVel = (AttackerVelocity.SizeSquared() > 100.0 ? AttackerVelocity.GetSafeNormal() : CarryDir) * EffectiveSpeed;
	const FVector FallbackSlideDir = ResolveFallbackSlideDirection(*Attacker, AttackerMover, SurfaceHit.ImpactNormal, CarryDir);
	const AActor* IgnoredActors[2] = { Attacker, Victim };

	FWallDragSurfaceTraceResult TraceResult;
	const bool bHasValidPath = UMoverTargetingLibrary::TraceWallDragSurfacePathFromHit(
		World, SurfaceHit, MoveVel, FallbackSlideDir, TraceParams, IgnoredActors, TraceResult);

	const ESurfaceDragType ClassifiedType = bHasValidPath
		? TraceResult.SurfaceType
		: WallDragSurface::ClassifySurfaceNormal(SurfaceHit.ImpactNormal, TraceParams.GroundMinNormalZ, TraceParams.CeilingMaxNormalZ);

	const FVector EffectiveTangent = bHasValidPath ? TraceResult.InitialTangent : FallbackSlideDir;
	const FVector EffectiveNormal = bHasValidPath ? TraceResult.InitialSurfaceNormal : SurfaceHit.ImpactNormal;
	const EWallDragWallSide WallSide = WallDragMath::ComputeWallSide(EffectiveTangent, EffectiveNormal);

	const EWallDragCarryImpactDecision Decision = WallDragMath::EvaluateCarryImpactDecision(
		ClassifiedType, GroundImpactBehavior, bHasValidPath, bHasGroundSceneOrFallback);

	UE_LOGF(LogWallDragTransitions, Log,
		"UWallDragTransition_SurfaceHit surface hit. SurfaceType=%d HasPath=%d Points=%d WallSide=%d Decision=%d",
		static_cast<int32>(ClassifiedType), bHasValidPath ? 1 : 0, TraceResult.SurfacePath.Num(),
		static_cast<int32>(WallSide), static_cast<int32>(Decision));

	FAbilityStateTransitionPayload Payload;
	Payload.TargetActor = Victim;

	if (Decision == EWallDragCarryImpactDecision::EnterWallDrag || Decision == EWallDragCarryImpactDecision::EnterGroundDrag)
	{
		FWallDragSurfaceTransitionData SurfaceData;
		SurfaceData.TraceResult = MoveTemp(TraceResult);
		SurfaceData.ImpactPoint = SurfaceHit.ImpactPoint;
		SurfaceData.ImpactNormal = SurfaceHit.ImpactNormal;
		SurfaceData.WallSide = WallSide;
		SurfaceData.CarrySessionId = CarryState->GetActiveCarrySessionId();
		SurfaceData.PairContactSessionId = CarryState->GetPairContactSessionId();
		SurfaceData.CarryUpdateSequence = CarryState->GetCarryUpdateSequence();
		SurfaceData.bHasTransitionedWallToGround = false;
		Payload.ExtraData.InitializeAs<FWallDragSurfaceTransitionData>(MoveTemp(SurfaceData));

		const FGameplayTag TargetTag = (Decision == EWallDragCarryImpactDecision::EnterGroundDrag) ? GroundDragStateTag : WallDragStateTag;
		return FAbilityStateTransitionResult::TransitionTo(TargetTag, Payload);
	}

	FWallDragFlingTransitionData FlingData;
	FlingData.bFromSurfaceDrag = true;
	FlingData.SurfaceType = ClassifiedType;
	FlingData.WallSide = WallSide;
	FlingData.ForwardOrTangent = EffectiveTangent;
	FlingData.SurfaceNormal = EffectiveNormal;
	FlingData.EndLocation = Victim->GetActorLocation();
	FlingData.CarrySessionId = CarryState->GetActiveCarrySessionId();
	FlingData.PairContactSessionId = CarryState->GetPairContactSessionId();
	FlingData.CarryUpdateSequence = CarryState->GetCarryUpdateSequence();
	Payload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(MoveTemp(FlingData));

	return FAbilityStateTransitionResult::TransitionTo(FlingStateTag, Payload);
}

UWallDragTransition_GrindEnd::UWallDragTransition_GrindEnd()
{
	GroundDragStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_GroundDrag;
	FlingStateTag = WallDragGameplayTags::Ability_ShinjukuShowdown_WallDrag_Fling;
	GroundTransitionTraceParams.MaxDistance = 4800.0f;
}

void UWallDragTransition_GrindEnd::OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	Super::OnStateEnter(OwnerState, Session);
	UnbindWallGrind();

	UWallGrindAuthorityComponent* GrindComp = nullptr;
	if (const UGameplayAbility_WallDragSurfaceDrag* SurfaceState = Cast<UGameplayAbility_WallDragSurfaceDrag>(OwnerState))
	{
		GrindComp = SurfaceState->GetWallGrindComponent();
	}
	if (!IsValid(GrindComp) && IsValid(Session))
	{
		GrindComp = UWallGrindAuthorityComponent::FindOrCreate(Session->GetOwner());
	}

	if (IsValid(GrindComp))
	{
		BoundWallGrindComp = GrindComp;
		WallGrindEndedHandle = GrindComp->OnPairEnded.AddUObject(this, &ThisClass::HandleWallGrindEnded);
	}
}

void UWallDragTransition_GrindEnd::OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session)
{
	UnbindWallGrind();
	Super::OnStateExit(OwnerState, Session);
}

void UWallDragTransition_GrindEnd::UnbindWallGrind()
{
	if (UWallGrindAuthorityComponent* GrindComp = BoundWallGrindComp.Get())
	{
		if (WallGrindEndedHandle.IsValid())
		{
			GrindComp->OnPairEnded.Remove(WallGrindEndedHandle);
		}
	}
	WallGrindEndedHandle.Reset();
	BoundWallGrindComp.Reset();
}

void UWallDragTransition_GrindEnd::HandleWallGrindEnded(AActor* Target, const EWallGrindEndReason Reason, const FWallGrindEndSnapshot& EndSnapshot)
{
	UGameplayAbility_WallDragSurfaceDrag* SurfaceState = Cast<UGameplayAbility_WallDragSurfaceDrag>(GetOwnerState());
	UInteractionSessionComponent* Session = GetSession();
	if (!IsValid(SurfaceState) || !SurfaceState->IsActive() || SurfaceState->IsTransitioning() || !IsValid(Session) || !Session->IsSessionActive())
	{
		return;
	}

	if (EndSnapshot.SessionId == 0 || EndSnapshot.SessionId != SurfaceState->GetActiveWallGrindSessionId())
	{
		return;
	}

	UE_LOGF(LogWallDragTransitions, Log,
		"UWallDragTransition_GrindEnd HandleWallGrindEnded SessionId=%llu Reason=%d SurfaceType=%d GroundTransition=%d Traveled=%.1f",
		EndSnapshot.SessionId, static_cast<int32>(Reason), static_cast<int32>(EndSnapshot.SurfaceType),
		EndSnapshot.bPathEndedAtGroundTransition ? 1 : 0, EndSnapshot.TotalTraveledDistance);

	if (Reason == EWallGrindEndReason::VictimBrokeFree
	    || Reason == EWallGrindEndReason::CancelledByAuthority
	    || Reason == EWallGrindEndReason::ParticipantInvalid)
	{
		Session->AbortSession(TEXT("WallGrindInterrupted"));
		return;
	}

	APawn* Attacker = Cast<APawn>(Session->GetOwner());
	APawn* Victim = Session->GetVictimPawn();
	const UWorld* World = Session->GetWorld();

	// 斜墙底部自然碰地且允许转贴地时，采样地面 3D 折线流转至 GroundDrag（攻方提前松键不转地）。
	if (bAllowWallToGroundTransition
	    && Reason != EWallGrindEndReason::ReleasedByAttacker
	    && EndSnapshot.bPathEndedAtGroundTransition
	    && EndSnapshot.SurfaceType == ESurfaceDragType::Wall
	    && !SurfaceState->HasTransitionedWallToGround()
	    && GroundDragStateTag.IsValid()
	    && IsValid(Attacker) && IsValid(Victim) && World != nullptr)
	{
		float VictimRadius = 34.0f;
		float VictimHalfHeight = 90.0f;
		WallDragMoverUtils::GetPawnCapsuleDimensions(*Victim, VictimRadius, VictimHalfHeight);

		FWallDragSurfaceTraceParams TraceParams = GroundTransitionTraceParams;
		TraceParams.CapsuleRadius = VictimRadius;
		TraceParams.CapsuleHalfHeight = VictimHalfHeight;
		TraceParams.Deceleration = GroundTransitionDeceleration;
		TraceParams.MinEntrySpeed = GroundTransitionMinEntrySpeed;

		FHitResult SyntheticGroundHit;
		SyntheticGroundHit.bBlockingHit = true;
		SyntheticGroundHit.ImpactPoint = EndSnapshot.GroundTransitionPoint;
		SyntheticGroundHit.ImpactNormal = EndSnapshot.GroundTransitionNormal.GetSafeNormal();

		const FVector GroundSlideDir = WallDragSurface::ProjectDirectionOntoSurface(
			EndSnapshot.EndTangent,
			SyntheticGroundHit.ImpactNormal,
			EndSnapshot.EndTangent.GetSafeNormal2D(),
			ESurfaceDragType::Ground,
			TraceParams.MaxWallPitchDegrees);

		const AActor* IgnoredActors[2] = { Attacker, Victim };
		FWallDragSurfaceTraceResult GroundTrace;
		if (UMoverTargetingLibrary::TraceWallDragSurfacePathFromHit(
			    World,
			    SyntheticGroundHit,
			    GroundSlideDir * static_cast<double>(GroundTransitionMinEntrySpeed),
			    GroundSlideDir,
			    TraceParams,
			    IgnoredActors,
			    GroundTrace)
		    && GroundTrace.SurfaceType == ESurfaceDragType::Ground
		    && YanWallGrindPath::ComputeTotalLength(GroundTrace.SurfacePath) >= MinGroundTransitionPathLength)
		{
			FWallDragSurfaceTransitionData GroundData;
			GroundData.TraceResult = MoveTemp(GroundTrace);
			GroundData.ImpactPoint = SyntheticGroundHit.ImpactPoint;
			GroundData.ImpactNormal = SyntheticGroundHit.ImpactNormal;
			GroundData.WallSide = SurfaceState->GetActiveWallSide();
			GroundData.PairContactSessionId = SurfaceState->GetPairContactSessionId();
			GroundData.bHasTransitionedWallToGround = true;

			FAbilityStateTransitionPayload GroundPayload;
			GroundPayload.TargetActor = Victim;
			GroundPayload.ExtraData.InitializeAs<FWallDragSurfaceTransitionData>(MoveTemp(GroundData));
			if (RequestTransition(GroundDragStateTag, GroundPayload))
			{
				return;
			}
		}
	}

	FWallDragFlingTransitionData FlingData;
	FlingData.bFromSurfaceDrag = true;
	FlingData.SurfaceType = EndSnapshot.SurfaceType;
	FlingData.WallSide = SurfaceState->GetActiveWallSide();
	FlingData.ForwardOrTangent = EndSnapshot.EndTangent;
	FlingData.SurfaceNormal = EndSnapshot.EndSurfaceNormal;
	FlingData.EndLocation = EndSnapshot.EndLocation;
	FlingData.PairContactSessionId = SurfaceState->GetPairContactSessionId();

	FAbilityStateTransitionPayload FlingPayload;
	FlingPayload.TargetActor = Victim;
	FlingPayload.ExtraData.InitializeAs<FWallDragFlingTransitionData>(MoveTemp(FlingData));
	RequestTransition(FlingStateTag, FlingPayload);
}
