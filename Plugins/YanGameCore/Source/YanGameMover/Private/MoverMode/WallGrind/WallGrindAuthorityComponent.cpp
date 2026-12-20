#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"

#include "AbilitySystemComponent.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "Clinch/YanClinchAuthorityComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Messages/VerbMessageHelpers.h"
#include "MovementMode.h"
#include "MoverComponent.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverLayeredMove/YanWallGrindPath.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallDrag/WallDragCarryTypes.h"
#include "MoverMode/WallGrind/ChaosCharacterWallGrindCheck.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Security/YanMoverAbilityAuth.h"
#include "YanChaosMoverBackend.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallGrindAuthorityComponent)

namespace
{
	// 冲突检查与占用只在服务端游戏线程执行。
	TMap<FObjectKey, TWeakObjectPtr<UWallGrindAuthorityComponent>> Participants;
	uint64 LastPairId = 0;
	constexpr double ConfirmTimeoutSeconds = 2.0;
	constexpr float SurfaceClearance = 5.f;
	constexpr EGameplayTagReplicationState GrabbedReplication = EGameplayTagReplicationState::CountToOwner;

	FGameplayTag GetWallGrindChannel()
	{
		static const FGameplayTag Channel = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.WallGrind"));
		return Channel;
	}

	TSharedPtr<FYanMoverAbilityAuth> FindAuth(const AActor& Actor)
	{
		const UWorld* World = Actor.GetWorld();
		const auto* Security = World ? World->GetSubsystem<UYanMoverSecuritySubsystem>() : nullptr;
		return Security ? Security->FindAuth(&Actor) : nullptr;
	}

	bool IsHeld(const UMoverComponent& Mover)
	{
		const auto* Input = Mover.GetLastInputCmd().InputCollection.FindDataByType<FYanCharacterInputs>();
		return Input && Input->bWantsToWallGrind;
	}

	bool IsWallGrindSceneLocked(const UMoverComponent& Mover)
	{
		return FContextualSceneMovementState::IsInSceneMode(Mover.GetSyncState())
			|| FContextualSceneMovementState::IsLocked(Mover.GetSyncState(), Mover.GetLastTimeStep().BaseSimTimeMs);
	}

	bool HasPairMove(const UMoverComponent* Mover, const uint64 Id)
	{
		return IsValid(Mover) && Mover->GetSyncState().LayeredMoves.GetActiveMoves().ContainsByPredicate([Id](const auto& Move)
		{
			if (!Move || Move->GetScriptStruct() != FYanLayeredMove_WallGrind::StaticStruct())
			{
				return false;
			}
			const auto& Grind = static_cast<const FYanLayeredMove_WallGrind&>(*Move);
			return Grind.SessionId == Id && !Grind.bSessionEnded;
		});
	}

	bool HasReachedWallGrindFrame(const UMoverComponent* Mover, const int32 Frame)
	{
		return !IsValid(Mover) || !Mover->IsRegistered() || Mover->GetLastTimeStep().ServerFrame >= Frame;
	}

	bool CanParticipate(const UMoverComponent& Mover, const AActor& Actor)
	{
		return !UWallGrindAuthorityComponent::IsParticipant(&Actor) && !UYanClinchAuthorityComponent::IsParticipant(&Actor)
			&& !IsWallGrindSceneLocked(Mover) && !Mover.HasGameplayTag(Mover_IsWallGrinding, true) && !Mover.HasGameplayTag(Mover_IsClinched, true);
	}

	const UChaosCharacterWallGrindCheck* FindWallGrindSettings(const UMoverComponent& Mover)
	{
		const auto FindIn = [](const TArray<TObjectPtr<UBaseMovementModeTransition>>& Transitions)
		{
			for (const auto& Transition : Transitions)
			{
				if (const auto* Result = Cast<UChaosCharacterWallGrindCheck>(Transition.Get()))
				{
					return Result;
				}
			}
			return static_cast<const UChaosCharacterWallGrindCheck*>(nullptr);
		};
		if (const auto* Mode = Mover.GetMovementMode())
		{
			if (const auto* Result = FindIn(Mode->Transitions))
			{
				return Result;
			}
		}
		return FindIn(Mover.Transitions);
	}

	bool IsPathClear(const UWorld& World, const UCapsuleComponent& Capsule, const FVector& Start, TConstArrayView<FVector> Path,
		const FVector& FrameOffset, const FCollisionQueryParams& Query)
	{
		const FCollisionShape Shape = FCollisionShape::MakeCapsule(FMath::Max(1.f, Capsule.GetScaledCapsuleRadius() - 2.f),
			FMath::Max(1.f, Capsule.GetScaledCapsuleHalfHeight() - 2.f));
		const auto IsBlocked = [&](const FVector& From, const FVector& To)
		{
			return World.SweepTestByChannel(From, To, Capsule.GetComponentQuat(), Capsule.GetCollisionObjectType(), Shape, Query);
		};
		FVector Previous = Start;
		for (int32 Index = 1; Index < Path.Num(); ++Index)
		{
			const FVector Offset = YanWallGrindPath::TransformFrameOffset(Path[Index] - Path[Index - 1], FrameOffset);
			const FVector SegmentStart = Path[Index - 1] + Offset;
			const FVector SegmentEnd = Path[Index] + Offset;
			if (IsBlocked(Previous, SegmentStart) || IsBlocked(SegmentStart, SegmentEnd))
			{
				return false;
			}
			Previous = SegmentEnd;
		}
		return true;
	}

	double GetNetworkDelay(const AActor& Actor)
	{
		const auto* Config = Actor.FindComponentByClass<UNetworkPhysicsSettingsComponent>();
		return Config ? Config->GetSettings().GeneralSettings.EventSchedulingMinDelaySeconds
			: UPhysicsSettings::Get()->PhysicsPrediction.MaxSupportedLatencyPrediction;
	}

	UChaosMoverSimulation* FindSimulation(const AActor* Owner)
	{
		auto* Backend = Owner ? Owner->FindComponentByClass<UYanChaosMoverBackendComponent>() : nullptr;
		return IsValid(Backend) ? Backend->GetSimulation() : nullptr;
	}

	bool IsNetworkPhysicsReady(UNetworkPhysicsComponent* Physics)
	{
		return IsValid(Physics) && Physics->GetNetworkPhysicsComponent_Internal();
	}

	void QueueNetworkStart(UNetworkPhysicsComponent& Physics, FYanLayeredMove_WallGrind& Move, const int32 LocalFrame)
	{
		FChaosMoverLayeredMoveAction Action;
		Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
		Action.Move.InitializeAsScriptStruct(FYanLayeredMove_WallGrind::StaticStruct(), reinterpret_cast<const uint8*>(&Move));
		Physics.EnqueueScheduledActionAtFrame_External(Action, 0u, LocalFrame, true);
	}

	void QueueNetworkStop(UNetworkPhysicsComponent& Physics, FWallGrindEndEffect& Stop, const int32 LocalFrame)
	{
		FChaosMoverInstantMovementEffectAction Action;
		Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
		Action.Effect.InitializeAsScriptStruct(FWallGrindEndEffect::StaticStruct(), reinterpret_cast<const uint8*>(&Stop));
		Physics.EnqueueScheduledActionAtFrame_External(Action, 0u, LocalFrame, true);
	}

	double ComputeGrindElapsedSeconds(const FYanLayeredMove_WallGrind& Move, const UMoverComponent& Mover)
	{
		const FMoverTimeStep& TimeStep = Mover.GetLastTimeStep();
		const double NowMs = Move.ServerStepMs > 0.0
			? static_cast<double>(TimeStep.ServerFrame) * Move.ServerStepMs
			: TimeStep.BaseSimTimeMs;
		return FMath::Max(0.0, (NowMs - Move.GrindStartSimTimeMs) / 1000.0);
	}

	EWallGrindEndReason DetermineNaturalEndReason(const FYanLayeredMove_WallGrind& Move)
	{
		const double TotalLength = Move.ComputePathTotalLength();
		const double NaturalDuration = YanWallGrindPath::ComputeDuration(Move.EntrySpeed, Move.Deceleration, TotalLength);
		if (Move.MaxGrindDurationSeconds > 0.0f && static_cast<double>(Move.MaxGrindDurationSeconds) < NaturalDuration - 1e-4)
		{
			return EWallGrindEndReason::DurationExpired;
		}
		if (YanWallGrindPath::ComputeStopDistance(Move.EntrySpeed, Move.Deceleration) <= TotalLength)
		{
			return EWallGrindEndReason::SpeedExhausted;
		}
		return EWallGrindEndReason::CompletedPath;
	}
}

UWallGrindAuthorityComponent::UWallGrindAuthorityComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

UWallGrindAuthorityComponent* UWallGrindAuthorityComponent::FindOrCreate(AActor* Owner)
{
	if (!IsInGameThread() || !IsValid(Owner) || !Owner->HasAuthority())
	{
		return nullptr;
	}

	UWallGrindAuthorityComponent* Component = Owner->FindComponentByClass<UWallGrindAuthorityComponent>();
	if (!Component)
	{
		Component = NewObject<UWallGrindAuthorityComponent>(Owner);
		Owner->AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	return Component;
}

bool UWallGrindAuthorityComponent::OpenWindow(UMoverComponent* Mover, const FSettings& InSettings,
	TSubclassOf<UGameplayEffect> InStunEffect, TSubclassOf<UGameplayEffect> InGrabbedEffect)
{
	AActor* Owner = IsValid(Mover) ? Mover->GetOwner() : nullptr;
	if (!IsInGameThread() || !IsValid(Owner) || !Owner->HasAuthority())
	{
		return false;
	}
	const auto Auth = FindAuth(*Owner);
	if (!Auth || !Auth->CanConsumeWindowActivation(GetWallGrindChannel()))
	{
		return false;
	}

	UWallGrindAuthorityComponent* Component = FindOrCreate(Owner);
	if (!Component || (Component->Pair && !Component->Pair->bEnding))
	{
		return false;
	}

	Component->AttackerMover = Mover;
	Component->Settings = InSettings;
	Component->StunEffect = InStunEffect;
	Component->GrabbedEffect = InGrabbedEffect;
	Component->bWaitingForHit = true;
	Component->SetComponentTickEnabled(true);
	return true;
}

void UWallGrindAuthorityComponent::CloseWindow(UMoverComponent* Mover)
{
	const AActor* Owner = IsValid(Mover) ? Mover->GetOwner() : nullptr;
	if (!IsInGameThread() || !IsValid(Owner) || !Owner->HasAuthority())
	{
		return;
	}
	if (auto* Component = Owner->FindComponentByClass<UWallGrindAuthorityComponent>(); Component && Component->AttackerMover.Get() == Mover)
	{
		Component->bWaitingForHit = false;
		Component->EndPair(EWallGrindEndReason::CancelledByAuthority);
	}
}

bool UWallGrindAuthorityComponent::IsParticipant(const AActor* Actor)
{
	const auto* Component = IsInGameThread() && Actor ? Participants.Find(FObjectKey(Actor)) : nullptr;
	return Component && Component->IsValid();
}

void UWallGrindAuthorityComponent::BreakFree(AActor* Target)
{
	if (!IsInGameThread() || !IsValid(Target) || !Target->HasAuthority())
	{
		return;
	}
	const auto* Entry = Participants.Find(FObjectKey(Target));
	auto* Component = Entry ? Entry->Get() : nullptr;
	const auto Current = Component ? Component->Pair : nullptr;
	if (Current && Current->Target.Get() == Target && Current->bStarted && !Current->bEnding
		&& Component->GetWorld()->GetTimeSeconds() >= Current->BreakFreeAt)
	{
		Component->EndPair(EWallGrindEndReason::VictimBrokeFree);
	}
}

uint64 UWallGrindAuthorityComponent::StartPreSampledPair(UMoverComponent* InAttackerMover, const FExternalPairStartParams& Params)
{
	AActor* Owner = GetOwner();
	AActor* Target = Params.Target;
	UWorld* World = GetWorld();
	if (!IsInGameThread() || !World || !IsValid(Owner) || !Owner->HasAuthority()
		|| !IsValid(InAttackerMover) || !IsValid(Target) || Target == Owner || !Target->HasAuthority())
	{
		return 0;
	}

	if (Params.TraceResult.SurfacePath.Num() < 2 || Params.EntrySpeed <= 0.0f)
	{
		return 0;
	}

	if (Pair && !Pair->bEnding)
	{
		return 0;
	}
	if (Pair && Pair->bEnding)
	{
		ClearPair();
	}

	UMoverComponent* TargetMover = Target->FindComponentByClass<UMoverComponent>();
	if (!IsValid(TargetMover) || !CanParticipate(*InAttackerMover, *Owner) || !CanParticipate(*TargetMover, *Target))
	{
		return 0;
	}

	const bool bNetworked = Owner->GetNetMode() != NM_Standalone;
	UNetworkPhysicsComponent* AttackerPhysics = Owner->FindComponentByClass<UNetworkPhysicsComponent>();
	UNetworkPhysicsComponent* TargetPhysics = Target->FindComponentByClass<UNetworkPhysicsComponent>();
	UChaosMoverSimulation* AttackerSim = bNetworked ? nullptr : FindSimulation(Owner);
	UChaosMoverSimulation* TargetSim = bNetworked ? nullptr : FindSimulation(Target);

	int32 StartFrame = INDEX_NONE;
	double StepMs = 0.0;
	if (!UE::YanMover::WallDrag::ComputeSynchronizedStartFrame(World, Owner, Target, StartFrame, StepMs))
	{
		return 0;
	}
	if ((bNetworked && (!IsNetworkPhysicsReady(AttackerPhysics) || !IsNetworkPhysicsReady(TargetPhysics)))
		|| (!bNetworked && (!IsValid(AttackerSim) || !IsValid(TargetSim))))
	{
		return 0;
	}

	AttackerMover = InAttackerMover;
	StunEffect = Params.StunEffect;
	GrabbedEffect = Params.GrabbedEffect;
	bWaitingForHit = false;

	Pair = MakeShared<FPair>();
	Pair->Id = ++LastPairId;
	Pair->TargetKey = FObjectKey(Target);
	Pair->Target = Target;
	Pair->TargetMover = TargetMover;
	Pair->AttackerPhysics = AttackerPhysics;
	Pair->TargetPhysics = TargetPhysics;
	Pair->StartFrame = StartFrame;
	Pair->DistanceStepIntervalCm = FMath::Max(0.0f, Params.DistanceStepIntervalCm);
	Pair->bRequireHoldInput = Params.bRequireHoldInput;
	Pair->bRequireAbilityAuthWindow = Params.bRequireAbilityAuthWindow;

	const double StepSeconds = StepMs * 0.001;
	const int32 UpcomingFrame = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
	const int32 DelayFrames = FMath::Max(0, StartFrame - UpcomingFrame);
	Pair->StartDeadline = World->GetTimeSeconds() + DelayFrames * StepSeconds + ConfirmTimeoutSeconds;

	const double DelayMs = FMath::Max(0.0, static_cast<double>(Params.GrindDelayMs));
	const double ScheduledStartMs = StepMs > UE_SMALL_NUMBER
		? static_cast<double>(StartFrame) * StepMs
		: FMath::Max(InAttackerMover->GetLastTimeStep().BaseSimTimeMs, TargetMover->GetLastTimeStep().BaseSimTimeMs);

	FYanLayeredMove_WallGrind AttackerMove;
	AttackerMove.SessionId = Pair->Id;
	AttackerMove.bIsAttacker = true;
	AttackerMove.SurfacePath = Params.TraceResult.SurfacePath;
	AttackerMove.SurfaceType = Params.TraceResult.SurfaceType;
	AttackerMove.StartFrame = StartFrame;
	AttackerMove.ServerStepMs = StepMs;
	AttackerMove.ScheduledStartSimTimeMs = ScheduledStartMs;
	AttackerMove.GrindStartSimTimeMs = ScheduledStartMs + DelayMs;
	AttackerMove.StartLocation = InAttackerMover->GetUpdatedComponentTransform().GetLocation();
	AttackerMove.PathFrameOffset = Params.AttackerFrameOffset;
	AttackerMove.EntrySpeed = Params.EntrySpeed;
	AttackerMove.Deceleration = FMath::Max(0.0f, Params.Deceleration);
	AttackerMove.MaxGrindDurationSeconds = FMath::Max(0.0f, Params.MaxGrindDurationSeconds);
	AttackerMove.PullDurationMs = FMath::Min(FMath::Max(0.0f, Params.PullDurationMs), static_cast<float>(DelayMs));
	AttackerMove.EaseExponent = FMath::Max(0.01f, Params.EaseExponent);
	AttackerMove.MaxHoldSpeed = FMath::Max(0.0f, Params.MaxHoldSpeed);
	AttackerMove.bControlOrientation = Params.bControlAttackerOrientation;
	AttackerMove.YawOffsetFromTangent = Params.AttackerYawOffsetFromTangent;
	AttackerMove.TurnRateDegrees = FMath::Max(1.0f, Params.TurnRateDegrees);
	AttackerMove.PreferredGrindMode = InAttackerMover->FindMovementModeByName(Params.PreferredGrindMode)
		? Params.PreferredGrindMode
		: NAME_None;

	const double EffectiveDur = AttackerMove.ComputeEffectiveDurationSeconds();
	AttackerMove.DurationMs = static_cast<float>(FMath::Max(1500.0, (EffectiveDur + DelayMs * 0.001 + 2.0) * 1000.0));

	FYanLayeredMove_WallGrind TargetMove = AttackerMove;
	TargetMove.bIsAttacker = false;
	TargetMove.StartLocation = TargetMover->GetUpdatedComponentTransform().GetLocation();
	TargetMove.PathFrameOffset = Params.VictimFrameOffset;
	TargetMove.bControlOrientation = Params.bControlVictimOrientation;
	TargetMove.YawOffsetFromTangent = Params.VictimYawOffsetFromTangent;
	TargetMove.PreferredGrindMode = TargetMover->FindMovementModeByName(Params.PreferredGrindMode)
		? Params.PreferredGrindMode
		: NAME_None;

	Pair->ReferenceMove = AttackerMove;
	Pair->EndSnapshot.SessionId = Pair->Id;
	Pair->EndSnapshot.SurfaceType = Params.TraceResult.SurfaceType;
	Pair->EndSnapshot.EndLocation = Params.TraceResult.SurfacePath[0].Location;
	Pair->EndSnapshot.EndTangent = Params.TraceResult.InitialTangent;
	Pair->EndSnapshot.EndSurfaceNormal = Params.TraceResult.InitialSurfaceNormal;
	Pair->EndSnapshot.bPathEndedAtGap = Params.TraceResult.bEndedAtGap;
	Pair->EndSnapshot.bPathEndedAtObstacle = Params.TraceResult.bEndedAtObstacle;
	Pair->EndSnapshot.bPathEndedAtGroundTransition = Params.TraceResult.bEndedAtGroundTransition;
	Pair->EndSnapshot.GroundTransitionPoint = Params.TraceResult.GroundTransitionPoint;
	Pair->EndSnapshot.GroundTransitionNormal = Params.TraceResult.GroundTransitionNormal;

	Participants.Add(FObjectKey(Owner), this);
	Participants.Add(Pair->TargetKey, this);
	Target->OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnTargetEndPlay);

	const TSharedPtr<FPair> Current = Pair;
	if (UAbilitySystemComponent* TargetAsc = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Target))
	{
		Current->TargetASC = TargetAsc;
		if (!TargetAsc->HasMatchingGameplayTag(Status_Grabbed))
		{
			Current->bOwnsLooseGrabbedTag = true;
			TargetAsc->AddLooseGameplayTag(Status_Grabbed, 1, GrabbedReplication);
		}
	}

	if (Pair != Current || Current->bEnding || !Current->TargetMover.IsValid() || !AttackerMover.IsValid())
	{
		return 0;
	}

	if (bNetworked)
	{
		const int32 LocalFrame = StartFrame - UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(World);
		QueueNetworkStart(*AttackerPhysics, AttackerMove, LocalFrame);
		QueueNetworkStart(*TargetPhysics, TargetMove, LocalFrame);
	}
	else
	{
		const FMoverTime ApplyTime(StartFrame, 0.0);
		const FMoverSchedulingInfo Schedule(ApplyTime, ApplyTime, /*bIsFixedDt=*/true);
		AttackerSim->QueueLayeredMove(FScheduledLayeredMove(Schedule, MakeShared<FYanLayeredMove_WallGrind>(AttackerMove)));
		TargetSim->QueueLayeredMove(FScheduledLayeredMove(Schedule, MakeShared<FYanLayeredMove_WallGrind>(TargetMove)));
	}

	SetComponentTickEnabled(true);
	return Current->Id;
}

void UWallGrindAuthorityComponent::StopActivePair(const EWallGrindEndReason Reason)
{
	if (!IsInGameThread())
	{
		return;
	}
	bWaitingForHit = false;
	EndPair(Reason);
}

uint64 UWallGrindAuthorityComponent::GetActiveSessionId() const
{
	return (Pair && !Pair->bEnding) ? Pair->Id : 0;
}

int32 UWallGrindAuthorityComponent::GetScheduledStartFrame() const
{
	return (Pair && !Pair->bEnding) ? Pair->StartFrame : INDEX_NONE;
}

bool UWallGrindAuthorityComponent::IsPairStarted() const
{
	return Pair && Pair->bStarted && !Pair->bEnding;
}

bool UWallGrindAuthorityComponent::GetCurrentSurfaceSnapshot(FWallGrindDistanceStepSnapshot& OutSnapshot) const
{
	const TSharedPtr<FPair> Current = Pair;
	const UMoverComponent* Attacker = AttackerMover.Get();
	if (!Current || !IsValid(Attacker))
	{
		return false;
	}

	const double ElapsedSec = ComputeGrindElapsedSeconds(Current->ReferenceMove, *Attacker);
	FVector SurfaceLoc;
	FVector Tangent;
	FVector Normal;
	double Traveled = 0.0;
	if (!Current->ReferenceMove.EvaluateSurfacePoseAtElapsed(ElapsedSec, SurfaceLoc, Tangent, Normal, Traveled))
	{
		return false;
	}

	OutSnapshot.SessionId = Current->Id;
	OutSnapshot.SurfaceType = Current->ReferenceMove.SurfaceType;
	OutSnapshot.StepIndex = Current->LastBroadcastStepIndex;
	OutSnapshot.TraveledDistance = Traveled;
	OutSnapshot.SurfaceLocation = SurfaceLoc;
	OutSnapshot.Tangent = Tangent;
	OutSnapshot.SurfaceNormal = Normal;
	return true;
}

void UWallGrindAuthorityComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bWaitingForHit = false;
	EndPair(EWallGrindEndReason::ParticipantInvalid);
	ClearPair();
	Super::EndPlay(EndPlayReason);
}

void UWallGrindAuthorityComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const AActor* Owner = GetOwner();
	const auto Auth = IsValid(Owner) ? FindAuth(*Owner) : nullptr;
	const FGameplayTag Channel = GetWallGrindChannel();
	if (Pair)
	{
		UpdatePair(Auth.Get(), Channel);
	}
	else if (bWaitingForHit)
	{
		if (!AttackerMover.IsValid() || !Auth || !Auth->CanConsumeWindowActivation(Channel))
		{
			bWaitingForHit = false;
		}
		else if (IsHeld(*AttackerMover.Get()))
		{
			TryStartPair(*Auth, Channel);
		}
	}
	if (!Pair && !bWaitingForHit)
	{
		SetComponentTickEnabled(false);
	}
}

void UWallGrindAuthorityComponent::TryStartPair(FYanMoverAbilityAuth& Auth, FGameplayTag Channel)
{
	AActor* Owner = GetOwner();
	UMoverComponent* Attacker = AttackerMover.Get();
	const auto* Check = FindWallGrindSettings(*Attacker);
	const FVector Velocity = Attacker->GetVelocity();
	const auto* AttackerCapsule = Attacker->GetUpdatedComponent<UCapsuleComponent>();
	if (!Check || !AttackerCapsule || !CanParticipate(*Attacker, *Owner)
		|| !YanMoverSecurity::IsFiniteVector(Velocity) || Velocity.Size2D() < FMath::Max(Settings.MinImpactSpeed, Check->MinImpactSpeed))
	{
		return;
	}

	FVector UnusedAnchor;
	APawn* Target = UMoverTargetingLibrary::FindClinchTarget(Attacker, Settings.SearchRadius, Settings.HalfAngleDegrees, 0.f, UnusedAnchor);
	UMoverComponent* TargetMover = IsValid(Target) ? Target->FindComponentByClass<UMoverComponent>() : nullptr;
	const auto* TargetCapsule = TargetMover ? TargetMover->GetUpdatedComponent<UCapsuleComponent>() : nullptr;
	if (!IsValid(TargetMover) || !TargetCapsule || !Target->HasAuthority() || !CanParticipate(*TargetMover, *Target))
	{
		return;
	}
	auto* TargetAsc = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Target);
	if (!IsValid(TargetAsc) || TargetAsc->HasMatchingGameplayTag(Status_Grabbed))
	{
		return;
	}

	FVector WallNormal;
	FYanLayeredMove_WallGrind AttackerMove;
	const FVector AttackerLocation = Attacker->GetUpdatedComponentTransform().GetLocation();
	const FVector TargetLocation = TargetMover->GetUpdatedComponentTransform().GetLocation();
	const float TargetWallClearance = TargetCapsule->GetScaledCapsuleRadius() + SurfaceClearance;
	const float Separation = FMath::Max(Settings.PairSeparation,
		AttackerCapsule->GetScaledCapsuleRadius() + TargetCapsule->GetScaledCapsuleRadius() + SurfaceClearance);
	if (!UMoverTargetingLibrary::TraceWallGrindPathWithNormal(Attacker, TargetLocation, Settings.WallProbeDistance,
		TargetWallClearance + Separation, Settings.StepDistance, Settings.Deceleration, Settings.MaxPoints,
		AttackerMove.Path, AttackerMove.EntrySpeed, WallNormal)
		|| !Check->CanStartWallGrind(AttackerLocation, Velocity, AttackerMove.Path, AttackerMove.EntrySpeed))
	{
		return;
	}

	const FVector Tangent = (AttackerMove.Path[1] - AttackerMove.Path[0]).GetSafeNormal2D();
	const double Side = FVector::DotProduct(YanWallGrindPath::TransformFrameOffset(Tangent, FVector::RightVector), WallNormal);
	const FVector TargetOffset(0.0, Side >= 0.0 ? -Separation : Separation, 0.0);
	UWorld* World = GetWorld();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(WallGrindPairPath), false, Owner);
	Query.AddIgnoredActor(Target);
	if (!IsPathClear(*World, *AttackerCapsule, AttackerLocation, AttackerMove.Path, FVector::ZeroVector, Query)
		|| !IsPathClear(*World, *TargetCapsule, TargetLocation, AttackerMove.Path, TargetOffset, Query))
	{
		return;
	}

	const bool bNetworked = Owner->GetNetMode() != NM_Standalone;
	auto* AttackerPhysics = Owner->FindComponentByClass<UNetworkPhysicsComponent>();
	auto* TargetPhysics = Target->FindComponentByClass<UNetworkPhysicsComponent>();
	const auto* Scene = World->GetPhysicsScene();
	const auto* Solver = Scene ? Scene->GetSolver() : nullptr;
	const double StepSeconds = Solver && Solver->IsUsingFixedDt() ? Solver->GetAsyncDeltaTime() : 0.0;
	const int32 UpcomingFrame = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
	auto* AttackerSim = bNetworked ? nullptr : FindSimulation(Owner);
	auto* TargetSim = bNetworked ? nullptr : FindSimulation(Target);
	if (UpcomingFrame == INDEX_NONE || (bNetworked && (StepSeconds <= UE_SMALL_NUMBER
		|| !IsNetworkPhysicsReady(AttackerPhysics) || !IsNetworkPhysicsReady(TargetPhysics)))
		|| (!bNetworked && (!IsValid(AttackerSim) || !IsValid(TargetSim))))
	{
		return;
	}
	const int32 DelayFrames = bNetworked
		? FMath::Max(1, FMath::CeilToInt32(FMath::Max(GetNetworkDelay(*Owner), GetNetworkDelay(*Target)) / StepSeconds)) : 0;
	const double DelayMs = FMath::Clamp(static_cast<double>(Settings.GrindDelayMs), 0.0, FMath::Max(0.0, static_cast<double>(Check->MaxGrindDelayMs)));
	if (Check->MaxDurationMs <= DelayMs || !Auth.TryConsumeWindowActivation(Channel))
	{
		return;
	}

	Pair = MakeShared<FPair>();
	Pair->Id = ++LastPairId;
	Pair->TargetKey = FObjectKey(Target);
	Pair->Target = Target;
	Pair->TargetMover = TargetMover;
	Pair->AttackerPhysics = AttackerPhysics;
	Pair->TargetPhysics = TargetPhysics;
	Pair->StartFrame = UpcomingFrame + DelayFrames;
	Pair->StartDeadline = World->GetTimeSeconds() + DelayFrames * StepSeconds + ConfirmTimeoutSeconds;
	Pair->bRequireHoldInput = true;
	Pair->bRequireAbilityAuthWindow = true;
	Participants.Add(FObjectKey(Owner), this);
	Participants.Add(Pair->TargetKey, this);
	Target->OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnTargetEndPlay);
	bWaitingForHit = false;

	AttackerMove.SessionId = Pair->Id;
	AttackerMove.bIsAttacker = true;
	AttackerMove.StartFrame = Pair->StartFrame;
	AttackerMove.ServerStepMs = StepSeconds * 1000.0;
	AttackerMove.ScheduledStartSimTimeMs = StepSeconds > UE_SMALL_NUMBER ? Pair->StartFrame * AttackerMove.ServerStepMs
		: FMath::Max(Attacker->GetLastTimeStep().BaseSimTimeMs, TargetMover->GetLastTimeStep().BaseSimTimeMs);
	AttackerMove.GrindStartSimTimeMs = AttackerMove.ScheduledStartSimTimeMs + DelayMs;
	AttackerMove.StartLocation = AttackerLocation;
	AttackerMove.PreferredGrindMode = Check->TransitionToMode;
	AttackerMove.DurationMs = Check->MaxDurationMs;
	AttackerMove.Deceleration = Check->Deceleration;
	AttackerMove.PullDurationMs = FMath::Min(Check->PullDurationMs, static_cast<float>(DelayMs));
	AttackerMove.MaxHoldSpeed = Check->MaxHoldSpeed;
	AttackerMove.EaseExponent = Check->EaseExponent;

	FYanLayeredMove_WallGrind TargetMove = AttackerMove;
	TargetMove.bIsAttacker = false;
	TargetMove.StartLocation = TargetLocation;
	TargetMove.PathFrameOffset = TargetOffset;
	TargetMove.bControlOrientation = true;
	TargetMove.YawOffsetFromTangent = Side >= 0.0 ? 90.f : -90.f;
	if (!TargetMover->FindMovementModeByName(TargetMove.PreferredGrindMode))
	{
		TargetMove.PreferredGrindMode = NAME_None;
	}

	Pair->ReferenceMove = AttackerMove;
	Pair->EndSnapshot.SessionId = Pair->Id;
	Pair->EndSnapshot.SurfaceType = ESurfaceDragType::Wall;
	Pair->EndSnapshot.EndLocation = AttackerMove.Path[0];
	Pair->EndSnapshot.EndTangent = Tangent;
	Pair->EndSnapshot.EndSurfaceNormal = WallNormal;

	const auto Current = Pair;
	Current->TargetASC = TargetAsc;
	Current->bOwnsLooseGrabbedTag = true;
	TargetAsc->AddLooseGameplayTag(Status_Grabbed, 1, GrabbedReplication);
	if (Pair != Current || Current->bEnding || !Current->TargetMover.IsValid() || !AttackerMover.IsValid())
	{
		return;
	}

	if (bNetworked)
	{
		if (!IsNetworkPhysicsReady(Current->AttackerPhysics.Get()) || !IsNetworkPhysicsReady(Current->TargetPhysics.Get()))
		{
			ClearPair();
			return;
		}
		const int32 LocalFrame = Current->StartFrame - UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(World);
		QueueNetworkStart(*AttackerPhysics, AttackerMove, LocalFrame);
		QueueNetworkStart(*TargetPhysics, TargetMove, LocalFrame);
	}
	else
	{
		if (!IsValid(AttackerSim) || !IsValid(TargetSim))
		{
			ClearPair();
			return;
		}
		const FMoverTime ApplyTime(Current->StartFrame, 0.0);
		const FMoverSchedulingInfo Schedule(ApplyTime, ApplyTime, /*bIsFixedDt=*/true);
		AttackerSim->QueueLayeredMove(FScheduledLayeredMove(Schedule, MakeShared<FYanLayeredMove_WallGrind>(AttackerMove)));
		TargetSim->QueueLayeredMove(FScheduledLayeredMove(Schedule, MakeShared<FYanLayeredMove_WallGrind>(TargetMove)));
	}
}

void UWallGrindAuthorityComponent::UpdatePair(FYanMoverAbilityAuth* Auth, FGameplayTag Channel)
{
	const auto Current = Pair;
	const auto* Attacker = AttackerMover.Get();
	const auto* TargetMover = Current->TargetMover.Get();
	const bool bAttackerActive = HasPairMove(Attacker, Current->Id);
	const bool bTargetActive = HasPairMove(TargetMover, Current->Id);
	const double Now = GetWorld()->GetTimeSeconds();
	if (Current->bEnding)
	{
		if ((!bAttackerActive && !bTargetActive
			&& HasReachedWallGrindFrame(Attacker, Current->EndFrame) && HasReachedWallGrindFrame(TargetMover, Current->EndFrame)) || Now >= Current->EndDeadline)
		{
			ClearPair();
		}
		return;
	}

	const bool bAuthInvalid = Current->bRequireAbilityAuthWindow && (!Auth || !Auth->IsWindowAuthorized(Channel));
	const bool bHoldReleased = Current->bRequireHoldInput && (!IsValid(Attacker) || !IsHeld(*Attacker));
	if (!IsValid(Attacker) || !IsValid(TargetMover) || !Current->Target.IsValid()
		|| bAuthInvalid || IsWallGrindSceneLocked(*Attacker) || IsWallGrindSceneLocked(*TargetMover))
	{
		EndPair(EWallGrindEndReason::ParticipantInvalid);
		return;
	}
	if (bHoldReleased)
	{
		EndPair(EWallGrindEndReason::CancelledByAuthority);
		return;
	}

	if (bAttackerActive && bTargetActive)
	{
		if (!Current->bStarted)
		{
			Current->bStarted = true;
			ApplyPairEffects(*Current);
			if (Pair != Current || Current->bEnding)
			{
				return;
			}
			OnPairStarted.Broadcast(Current->Id, Current->Target.Get(), Current->ReferenceMove.SurfaceType);
			if (Pair != Current || Current->bEnding)
			{
				return;
			}
		}

		UpdateDistanceProgress(*Current, *Attacker);
		return;
	}

	// 场景锁可能只丢弃一人的开始 Action；或者双方已自然滑至折线终点/时长上限
	if (Current->bStarted)
	{
		const EWallGrindEndReason NaturalReason = DetermineNaturalEndReason(Current->ReferenceMove);
		RefreshEndSnapshot(*Current, Current->ReferenceMove.ComputeEffectiveDurationSeconds());
		EndPair(NaturalReason);
		return;
	}

	if (Now >= Current->StartDeadline
		|| (HasReachedWallGrindFrame(Attacker, Current->StartFrame) && HasReachedWallGrindFrame(TargetMover, Current->StartFrame)))
	{
		EndPair(EWallGrindEndReason::ParticipantInvalid);
	}
}

void UWallGrindAuthorityComponent::UpdateDistanceProgress(FPair& Current, const UMoverComponent& Attacker)
{
	const double ElapsedSec = ComputeGrindElapsedSeconds(Current.ReferenceMove, Attacker);
	RefreshEndSnapshot(Current, ElapsedSec);

	if (Current.DistanceStepIntervalCm <= 0.0f)
	{
		return;
	}

	const double StepInterval = static_cast<double>(Current.DistanceStepIntervalCm);
	const double Traveled = Current.EndSnapshot.TotalTraveledDistance;
	const TSharedPtr<FPair> Guard = Pair;

	while (static_cast<double>(Current.LastBroadcastStepIndex + 1) * StepInterval <= Traveled + UE_DOUBLE_KINDA_SMALL_NUMBER)
	{
		++Current.LastBroadcastStepIndex;
		const double MilestoneDist = static_cast<double>(Current.LastBroadcastStepIndex) * StepInterval;

		FWallGrindDistanceStepSnapshot StepSnapshot;
		StepSnapshot.SessionId = Current.Id;
		StepSnapshot.SurfaceType = Current.ReferenceMove.SurfaceType;
		StepSnapshot.StepIndex = Current.LastBroadcastStepIndex;
		StepSnapshot.TraveledDistance = MilestoneDist;

		if (Current.ReferenceMove.UsesSurfacePath())
		{
			YanWallGrindPath::EvaluateSurfaceAtDistance(
				Current.ReferenceMove.SurfacePath, MilestoneDist,
				StepSnapshot.SurfaceLocation, StepSnapshot.Tangent, StepSnapshot.SurfaceNormal);
		}
		else
		{
			YanWallGrindPath::EvaluateAtDistance(
				Current.ReferenceMove.Path, MilestoneDist,
				StepSnapshot.SurfaceLocation, StepSnapshot.Tangent);
			StepSnapshot.SurfaceNormal = Current.EndSnapshot.EndSurfaceNormal;
		}

		OnPairDistanceStep.Broadcast(Current.Target.Get(), StepSnapshot);
		if (Pair != Guard || Current.bEnding)
		{
			return;
		}
	}
}

void UWallGrindAuthorityComponent::RefreshEndSnapshot(FPair& Current, const double GrindElapsedSeconds) const
{
	FVector SurfaceLoc;
	FVector Tangent;
	FVector Normal;
	double Traveled = 0.0;
	if (Current.ReferenceMove.EvaluateSurfacePoseAtElapsed(GrindElapsedSeconds, SurfaceLoc, Tangent, Normal, Traveled))
	{
		Current.EndSnapshot.EndLocation = SurfaceLoc;
		Current.EndSnapshot.EndTangent = Tangent;
		Current.EndSnapshot.EndSurfaceNormal = Normal;
		Current.EndSnapshot.TotalTraveledDistance = Traveled;
		Current.EndSnapshot.TotalElapsedSeconds = FMath::Max(0.0, GrindElapsedSeconds);
	}
}

void UWallGrindAuthorityComponent::EndPair(const EWallGrindEndReason Reason)
{
	const auto Current = Pair;
	if (!Current || Current->bEnding)
	{
		return;
	}
	Current->bEnding = true;
	Current->EndReason = Reason;

	if (const UMoverComponent* Attacker = AttackerMover.Get(); IsValid(Attacker))
	{
		if (Current->bStarted)
		{
			const double ElapsedSec = (Reason == EWallGrindEndReason::CompletedPath
				|| Reason == EWallGrindEndReason::SpeedExhausted
				|| Reason == EWallGrindEndReason::DurationExpired)
				? Current->ReferenceMove.ComputeEffectiveDurationSeconds()
				: ComputeGrindElapsedSeconds(Current->ReferenceMove, *Attacker);
			RefreshEndSnapshot(*Current, ElapsedSec);
		}
		else if (Reason == EWallGrindEndReason::ReleasedByAttacker)
		{
			RefreshEndSnapshot(*Current, 0.0);
		}
	}

	// 攻方主动提前松键时并非抵达路径尽头，清除预采样末端边界标记以避免误触发墙底转地。
	if (Reason == EWallGrindEndReason::ReleasedByAttacker)
	{
		Current->EndSnapshot.bPathEndedAtGroundTransition = false;
		Current->EndSnapshot.bPathEndedAtGap = false;
		Current->EndSnapshot.bPathEndedAtObstacle = false;
	}

	const bool bAttackerActive = HasPairMove(AttackerMover.Get(), Current->Id);
	const bool bTargetActive = HasPairMove(Current->TargetMover.Get(), Current->Id);

	// 双方均已自然结束时立刻完成清理并广播，支持同帧无缝转接地面摩擦或甩飞
	if (!bAttackerActive && !bTargetActive
		&& HasReachedWallGrindFrame(AttackerMover.Get(), Current->StartFrame)
		&& HasReachedWallGrindFrame(Current->TargetMover.Get(), Current->StartFrame))
	{
		ClearPair();
		return;
	}

	UWorld* World = GetWorld();
	if (World && IsValid(GetOwner()))
	{
		const bool bNetworked = GetOwner()->GetNetMode() != NM_Standalone;
		const int32 Upcoming = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
		Current->EndFrame = FMath::Max(Current->StartFrame, Upcoming + 1);
		Current->EndDeadline = FMath::Max(World->GetTimeSeconds() + ConfirmTimeoutSeconds, Current->StartDeadline);
		FWallGrindEndEffect Stop;
		Stop.SessionId = Current->Id;
		const auto QueueStop = [&](UMoverComponent* Mover, UNetworkPhysicsComponent* Physics)
		{
			if (bNetworked && IsNetworkPhysicsReady(Physics))
			{
				QueueNetworkStop(*Physics, Stop, Current->EndFrame - UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(World));
			}
			else if (IsValid(Mover) && Mover->IsRegistered())
			{
				if (auto* Simulation = FindSimulation(Mover->GetOwner()); !bNetworked && IsValid(Simulation))
				{
					const FMoverSchedulingInfo Schedule(FMoverTime(Upcoming, 0.0), FMoverTime(Current->EndFrame, 0.0), /*bIsFixedDt=*/true);
					Simulation->QueueInstantMovementEffect(FScheduledInstantMovementEffect(Schedule, MakeShared<FWallGrindEndEffect>(Stop)));
				}
				else
				{
					Mover->QueueInstantMovementEffect(FQueueInstantMovementEffectParams(MakeShared<FWallGrindEndEffect>(Stop)));
				}
			}
		};
		QueueStop(AttackerMover.Get(), Current->AttackerPhysics.Get());
		QueueStop(Current->TargetMover.Get(), Current->TargetPhysics.Get());
	}

	Current->RemoveEffects();
	BroadcastPairEnded(Current);
}

void UWallGrindAuthorityComponent::ClearPair()
{
	const auto Current = MoveTemp(Pair);
	if (!Current)
	{
		return;
	}
	Participants.Remove(FObjectKey(GetOwner()));
	Participants.Remove(Current->TargetKey);
	if (AActor* Target = Current->Target.Get())
	{
		Target->OnEndPlay.RemoveDynamic(this, &ThisClass::OnTargetEndPlay);
	}
	Current->RemoveEffects();
	BroadcastPairEnded(Current);
}

void UWallGrindAuthorityComponent::BroadcastPairEnded(const TSharedPtr<FPair>& EndedPair)
{
	if (!EndedPair || EndedPair->bEndedBroadcast)
	{
		return;
	}
	EndedPair->bEndedBroadcast = true;
	OnPairEnded.Broadcast(EndedPair->Target.Get(), EndedPair->EndReason, EndedPair->EndSnapshot);
}

void UWallGrindAuthorityComponent::OnTargetEndPlay(AActor* Actor, EEndPlayReason::Type Reason)
{
	EndPair(EWallGrindEndReason::ParticipantInvalid);
}

void UWallGrindAuthorityComponent::FPair::RemoveEffects()
{
	const auto Applied = MoveTemp(Effects);
	const bool bRemoveLooseTag = bOwnsLooseGrabbedTag;
	bOwnsLooseGrabbedTag = false;
	if (auto* Asc = TargetASC.Get())
	{
		for (const auto& Handle : Applied)
		{
			Asc->RemoveActiveGameplayEffect(Handle, /*StacksToRemove=*/1);
		}
		if (bRemoveLooseTag)
		{
			Asc->RemoveLooseGameplayTag(Status_Grabbed, 1, GrabbedReplication);
		}
	}
}

void UWallGrindAuthorityComponent::ApplyPairEffects(FPair& Current)
{
	auto* SourceAsc = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(GetOwner());
	auto* TargetAsc = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Current.Target.Get());
	if (!IsValid(TargetAsc))
	{
		EndPair(EWallGrindEndReason::ParticipantInvalid);
		return;
	}
	Current.TargetASC = TargetAsc;
	Current.BreakFreeAt = TNumericLimits<double>::Max();
	const double Now = GetWorld()->GetTimeSeconds();
	double StunSeconds = 0.0;
	const auto Apply = [&](TSubclassOf<UGameplayEffect> EffectClass)
	{
		FActiveGameplayEffectHandle Handle;
		if (!EffectClass || Current.bEnding || !IsValid(SourceAsc) || !IsValid(TargetAsc))
		{
			return Handle;
		}
		FGameplayEffectQuery Query;
		Query.EffectDefinition = EffectClass;
		TMap<FActiveGameplayEffectHandle, int32> ExistingStacks;
		for (const auto& Existing : TargetAsc->GetActiveEffects(Query))
		{
			ExistingStacks.Add(Existing, TargetAsc->GetCurrentStackCount(Existing));
		}
		FGameplayEffectContextHandle Context = SourceAsc->MakeEffectContext();
		Context.AddInstigator(GetOwner(), GetOwner());
		const auto Spec = SourceAsc->MakeOutgoingSpec(EffectClass, 1.f, Context);
		if (Spec.IsValid())
		{
			Handle = SourceAsc->ApplyGameplayEffectSpecToTarget(*Spec.Data, TargetAsc);
			if (IsValid(TargetAsc) && Handle.IsValid() && TargetAsc->GetCurrentStackCount(Handle) > ExistingStacks.FindRef(Handle))
			{
				Current.Effects.Add(Handle);
			}
		}
		return Handle;
	};

	const auto Stun = Apply(StunEffect);
	if (IsValid(TargetAsc))
	{
		if (const auto* Effect = TargetAsc->GetActiveGameplayEffect(Stun))
		{
			StunSeconds = FMath::Max(0.f, Effect->GetTimeRemaining(Now));
		}
	}
	Apply(GrabbedEffect);
	if (!Current.bEnding && IsValid(TargetAsc) && !TargetAsc->HasMatchingGameplayTag(Status_Grabbed))
	{
		Current.bOwnsLooseGrabbedTag = true;
		TargetAsc->AddLooseGameplayTag(Status_Grabbed, 1, GrabbedReplication);
	}
	Current.BreakFreeAt = Now + StunSeconds;
	if (Current.bEnding)
	{
		Current.RemoveEffects();
	}
}
