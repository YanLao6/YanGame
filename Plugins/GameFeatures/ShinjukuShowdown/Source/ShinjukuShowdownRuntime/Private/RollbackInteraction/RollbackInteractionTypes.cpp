#include "RollbackInteraction/RollbackInteractionTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RollbackInteractionTypes)

namespace RollbackInteractionTags
{
	UE_DEFINE_GAMEPLAY_TAG(Ability_ShinjukuShowdown_RollbackThrow, "Ability.ShinjukuShowdown.RollbackThrow");
	UE_DEFINE_GAMEPLAY_TAG(Ability_ShinjukuShowdown_RollbackPairedMovement, "Ability.ShinjukuShowdown.RollbackPairedMovement");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_RollbackThrow, "Mover.ShinjukuShowdown.RollbackThrow");
}

namespace
{
	bool IsFiniteVector(const FVector& Value)
	{
		return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
	}

	int64 ElapsedFrames(const int32 Frame, const int32 StartFrame)
	{
		return static_cast<int64>(Frame) - static_cast<int64>(StartFrame);
	}

	void BeginPhase(FRollbackInteractionSyncState& State, const ERollbackInteractionPhase Phase, const int32 Frame)
	{
		State.Phase = Phase;
		State.PhaseStartFrame = Frame;
	}

	bool IsValidStateForFrame(const FRollbackInteractionSyncState& State, const int32 Frame)
	{
		return static_cast<uint8>(State.Phase) <= static_cast<uint8>(ERollbackInteractionPhase::TechRecovery)
			&& (State.Phase == ERollbackInteractionPhase::Idle || (State.PhaseStartFrame >= 0 && State.PhaseStartFrame <= Frame))
			&& IsFiniteVector(State.Anchor)
			&& IsFiniteVector(State.Forward)
			&& IsFiniteVector(State.StartLocation)
			&& IsFiniteVector(State.TargetLocation)
			&& FMath::IsFinite(State.TargetYaw);
	}

	bool IsGrabbablePhase(const ERollbackInteractionPhase Phase)
	{
		return Phase == ERollbackInteractionPhase::Idle
			|| Phase == ERollbackInteractionPhase::Startup
			|| Phase == ERollbackInteractionPhase::Active
			|| Phase == ERollbackInteractionPhase::Recovery
			|| Phase == ERollbackInteractionPhase::WhiffRecovery;
	}

	FVector ResolveHorizontalAimForward(const FRollbackCombatantSnapshot& Snapshot)
	{
		const FVector ControlFwd = Snapshot.ControlForward.GetSafeNormal2D();
		if (!ControlFwd.IsNearlyZero())
		{
			return ControlFwd;
		}
		const FVector ActorFwd = Snapshot.Forward.GetSafeNormal2D();
		return ActorFwd.IsNearlyZero() ? FVector::ForwardVector : ActorFwd;
	}

	FVector ComputeThrowRelativeWorldLocation(const FVector& Anchor, const FVector& Forward, const FVector& RelativeOffset)
	{
		const FVector UnitFwd = Forward.GetSafeNormal2D();
		const FQuat BasisRot = UnitFwd.IsNearlyZero() ? FQuat::Identity : UnitFwd.Rotation().Quaternion();
		return Anchor + BasisRot.RotateVector(RelativeOffset);
	}

	void EnterTechRecoveryPair(
		const int32 ServerFrame,
		const float PushbackDistance,
		const FRollbackCombatantSnapshot& FirstSnap,
		const FRollbackCombatantSnapshot& SecondSnap,
		FRollbackInteractionSyncState& FirstState,
		FRollbackInteractionSyncState& SecondState)
	{
		FVector SeparationDir = (SecondSnap.Location - FirstSnap.Location).GetSafeNormal2D();
		if (SeparationDir.IsNearlyZero())
		{
			SeparationDir = ResolveHorizontalAimForward(FirstSnap);
		}
		const double HalfPush = static_cast<double>(FMath::Max(0.0f, PushbackDistance));

		const auto SetupTechSide = [ServerFrame](
			const FRollbackCombatantSnapshot& SelfSnap,
			const uint32 OtherId,
			const FVector& PushDir,
			const double PushDist,
			FRollbackInteractionSyncState& OutState)
		{
			const FVector Facing = ResolveHorizontalAimForward(SelfSnap);
			BeginPhase(OutState, ERollbackInteractionPhase::TechRecovery, ServerFrame);
			OutState.Style = ERollbackInteractionStyle::Throw;
			OutState.bIsFollower = false;
			OutState.PartnerCombatantId = OtherId;
			OutState.ActiveSessionId = 0;
			OutState.GrabFrame = INDEX_NONE;
			OutState.Anchor = SelfSnap.Location;
			OutState.Forward = Facing;
			OutState.StartLocation = SelfSnap.Location;
			OutState.TargetLocation = SelfSnap.Location + PushDir * PushDist;
			OutState.TargetYaw = static_cast<float>(Facing.Rotation().Yaw);
		};

		SetupTechSide(FirstSnap, SecondSnap.CombatantId, -SeparationDir, HalfPush, FirstState);
		SetupTechSide(SecondSnap, FirstSnap.CombatantId, SeparationDir, HalfPush, SecondState);
	}

	bool CanGrabCandidate(
		const FRollbackInteractionActionRule& Rule,
		const FRollbackCombatantSnapshot& AttackerSnap,
		const FRollbackCombatantSnapshot& VictimSnap,
		const FRollbackInteractionSyncState& AttackState,
		const FRollbackInteractionSyncState& VictimState,
		double& OutHorizontalDistSq)
	{
		OutHorizontalDistSq = TNumericLimits<double>::Max();

		if (AttackState.Phase != ERollbackInteractionPhase::Active || !VictimSnap.bAvailable || !IsGrabbablePhase(VictimState.Phase))
		{
			return false;
		}

		const bool bVictimStarting = (VictimState.Phase == ERollbackInteractionPhase::Startup || VictimState.Phase == ERollbackInteractionPhase::Active);
		if (Rule.bRequireGroundedVictim && !VictimSnap.bGrounded && !bVictimStarting)
		{
			return false;
		}

		const FVector Offset = VictimSnap.Location - AttackerSnap.Location;
		if (!IsFiniteVector(Offset) || FMath::Abs(Offset.Z) > static_cast<double>(Rule.MaxHeightDifference))
		{
			return false;
		}

		const double DistSq2D = Offset.SizeSquared2D();
		if (DistSq2D > FMath::Square(static_cast<double>(Rule.Range)))
		{
			return false;
		}

		const FVector Direction = !AttackState.Forward.GetSafeNormal2D().IsNearlyZero()
			? AttackState.Forward.GetSafeNormal2D()
			: ResolveHorizontalAimForward(AttackerSnap);
		if (Direction.IsNearlyZero())
		{
			return false;
		}

		if (DistSq2D > UE_SMALL_NUMBER && Rule.HalfAngleDegrees < 179.5f)
		{
			const double MinDot = FMath::Cos(FMath::DegreesToRadians(static_cast<double>(Rule.HalfAngleDegrees)));
			if (FVector::DotProduct(Direction, Offset.GetSafeNormal2D()) < MinDot)
			{
				return false;
			}
		}

		OutHorizontalDistSq = DistSq2D;
		return true;
	}

	void AdvanceUnpairedCombatant(
		const int32 ServerFrame,
		const bool bPressed,
		const uint8 PressedSlot,
		const FRollbackCombatantSnapshot& Snapshot,
		FRollbackInteractionSyncState& State)
	{
		const FRollbackInteractionActionRule* ActiveRule = Snapshot.FindRule(State.ActionSlot);
		const int64 Elapsed = ElapsedFrames(ServerFrame, State.PhaseStartFrame);

		switch (State.Phase)
		{
		case ERollbackInteractionPhase::Idle:
		{
			State.TargetLocation = Snapshot.Location;
			if (bPressed)
			{
				const FRollbackInteractionActionRule* PressedRule = Snapshot.FindRule(PressedSlot);
				if (PressedRule && PressedRule->IsValid() && (!PressedRule->bRequireGroundedAttacker || Snapshot.bGrounded))
				{
					const FVector AimForward = ResolveHorizontalAimForward(Snapshot);
					State.Style = PressedRule->Style;
					State.ActionSlot = PressedSlot;
					State.AttackSequence = State.LastInputSequence;
					State.bIsFollower = false;
					State.PartnerCombatantId = 0;
					State.ActiveSessionId = 0;
					State.GrabFrame = INDEX_NONE;
					State.StartLocation = Snapshot.Location;
					State.Anchor = Snapshot.Location;
					State.Forward = AimForward;
					State.TargetLocation = Snapshot.Location;
					State.TargetYaw = static_cast<float>(AimForward.Rotation().Yaw);
					BeginPhase(State, ERollbackInteractionPhase::Startup, ServerFrame);
				}
			}
			break;
		}
		case ERollbackInteractionPhase::Startup:
		{
			if (!ActiveRule || !ActiveRule->IsValid())
			{
				State.ResetInteraction();
				break;
			}
			if (ActiveRule->bAllowMovementDuringStartup)
			{
				const FVector AimForward = ResolveHorizontalAimForward(Snapshot);
				State.StartLocation = Snapshot.Location;
				State.Anchor = Snapshot.Location;
				State.Forward = AimForward;
				State.TargetLocation = Snapshot.Location;
				State.TargetYaw = static_cast<float>(AimForward.Rotation().Yaw);
			}
			if (Elapsed >= ActiveRule->StartupFrames)
			{
				BeginPhase(State, ERollbackInteractionPhase::Active, ServerFrame);
			}
			break;
		}
		case ERollbackInteractionPhase::Active:
		{
			if (!ActiveRule || !ActiveRule->IsValid())
			{
				State.ResetInteraction();
				break;
			}
			if (ActiveRule->bAllowMovementDuringStartup)
			{
				const FVector AimForward = ResolveHorizontalAimForward(Snapshot);
				State.StartLocation = Snapshot.Location;
				State.Anchor = Snapshot.Location;
				State.Forward = AimForward;
				State.TargetLocation = Snapshot.Location;
				State.TargetYaw = static_cast<float>(AimForward.Rotation().Yaw);
			}
			if (Elapsed >= ActiveRule->ActiveFrames)
			{
				if (ActiveRule->WhiffRecoveryFrames > 0)
				{
					BeginPhase(State, ERollbackInteractionPhase::WhiffRecovery, ServerFrame);
				}
				else
				{
					State.ResetInteraction();
					State.TargetLocation = Snapshot.Location;
				}
			}
			break;
		}
		case ERollbackInteractionPhase::Recovery:
		case ERollbackInteractionPhase::WhiffRecovery:
		case ERollbackInteractionPhase::TechRecovery:
		{
			int32 Duration = 18;
			if (ActiveRule && ActiveRule->IsValid())
			{
				Duration = (State.Phase == ERollbackInteractionPhase::Recovery)
					? ActiveRule->RecoveryFrames
					: ((State.Phase == ERollbackInteractionPhase::WhiffRecovery)
						? ActiveRule->WhiffRecoveryFrames
						: ActiveRule->TechRecoveryFrames);
			}
			if (Elapsed >= Duration)
			{
				State.ResetInteraction();
				State.TargetLocation = Snapshot.Location;
			}
			break;
		}
		default:
			break;
		}
	}
}

bool FRollbackInteractionTrajectory::SampleAtTime(
	const float TimeSeconds,
	FVector& OutLeaderLocalLocation,
	float& OutLeaderLocalYawDegrees,
	FVector& OutFollowerLocalLocation,
	float& OutFollowerLocalYawDegrees) const
{
	if (!IsValid())
	{
		return false;
	}

	const int32 LastIdx = LeaderSamples.Num() - 1;
	if (LastIdx == 0 || TimeSeconds <= 0.0f)
	{
		OutLeaderLocalLocation = LeaderSamples[0].Location;
		OutLeaderLocalYawDegrees = LeaderSamples[0].YawDegrees;
		OutFollowerLocalLocation = FollowerSamples[0].Location;
		OutFollowerLocalYawDegrees = FollowerSamples[0].YawDegrees;
		return true;
	}

	const float ClampedTime = FMath::Clamp(TimeSeconds, 0.0f, FMath::Max(0.0f, DurationSeconds));
	const float FloatIndex = ClampedTime / SampleIntervalSeconds;
	const int32 Idx0 = FMath::Clamp(FMath::FloorToInt(FloatIndex), 0, LastIdx);
	const int32 Idx1 = FMath::Min(Idx0 + 1, LastIdx);
	const float Frac = (Idx1 > Idx0) ? FMath::Clamp(FloatIndex - static_cast<float>(Idx0), 0.0f, 1.0f) : 0.0f;

	const FRollbackTrajectorySample& L0 = LeaderSamples[Idx0];
	const FRollbackTrajectorySample& L1 = LeaderSamples[Idx1];
	OutLeaderLocalLocation = FMath::Lerp(L0.Location, L1.Location, static_cast<double>(Frac));
	OutLeaderLocalYawDegrees = static_cast<float>(FRotator::NormalizeAxis(
		L0.YawDegrees + FMath::FindDeltaAngleDegrees(L0.YawDegrees, L1.YawDegrees) * Frac));

	const FRollbackTrajectorySample& F0 = FollowerSamples[Idx0];
	const FRollbackTrajectorySample& F1 = FollowerSamples[Idx1];
	OutFollowerLocalLocation = FMath::Lerp(F0.Location, F1.Location, static_cast<double>(Frac));
	OutFollowerLocalYawDegrees = static_cast<float>(FRotator::NormalizeAxis(
		F0.YawDegrees + FMath::FindDeltaAngleDegrees(F0.YawDegrees, F1.YawDegrees) * Frac));
	return true;
}

bool FRollbackInteractionActionRule::IsValid() const
{
	return StartupFrames >= 1 && StartupFrames <= 120
		&& ActiveFrames >= 1 && ActiveFrames <= 120
		&& TechFrames >= 0 && TechFrames <= 120
		&& ExecuteFrames >= 1 && ExecuteFrames <= 600
		&& RecoveryFrames >= 0 && RecoveryFrames <= 240
		&& WhiffRecoveryFrames >= 0 && WhiffRecoveryFrames <= 240
		&& TechRecoveryFrames >= 1 && TechRecoveryFrames <= 240
		&& FMath::IsFinite(Range) && Range >= 10.0f
		&& FMath::IsFinite(MaxHeightDifference) && MaxHeightDifference >= 0.0f
		&& FMath::IsFinite(HalfAngleDegrees) && HalfAngleDegrees >= 1.0f && HalfAngleDegrees <= 180.0f
		&& IsFiniteVector(ThrowRelativeOffset)
		&& FMath::IsFinite(ThrowRelativeYawDegrees)
		&& FMath::IsFinite(ThrowDistance) && ThrowDistance >= 1.0f
		&& FMath::IsFinite(ThrowHeight) && ThrowHeight >= 0.0f
		&& FMath::IsFinite(TechPushbackDistance) && TechPushbackDistance >= 0.0f;
}

FMoverDataStructBase* FRollbackInteractionInputs::Clone() const
{
	return new FRollbackInteractionInputs(*this);
}

bool FRollbackInteractionInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	Ar << PressSequence << ActionSlot << HoldMask;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FRollbackInteractionInputs::GetScriptStruct() const
{
	return StaticStruct();
}

bool FRollbackInteractionInputs::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FRollbackInteractionInputs& Other = static_cast<const FRollbackInteractionInputs&>(AuthorityState);
	return PressSequence != Other.PressSequence
		|| ActionSlot != Other.ActionSlot
		|| HoldMask != Other.HoldMask;
}

void FRollbackInteractionInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FRollbackInteractionInputs&>(Pct >= 1.0f ? To : From);
}

void FRollbackInteractionInputs::Merge(const FMoverDataStructBase& From)
{
	const FRollbackInteractionInputs& Other = static_cast<const FRollbackInteractionInputs&>(From);
	if (RollbackInteraction::IsNewerSequence(Other.PressSequence, PressSequence))
	{
		PressSequence = Other.PressSequence;
		ActionSlot = Other.ActionSlot;
		HoldMask = Other.HoldMask;
	}
	else if (Other.PressSequence == PressSequence)
	{
		HoldMask = Other.HoldMask;
	}
}

void FRollbackInteractionInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("PressSequence: %u | ActionSlot: %u | HoldMask: 0x%02x\n", PressSequence, ActionSlot, HoldMask);
}

bool FRollbackInteractionSyncState::IsThrowMovementLocked(const FRollbackInteractionActionRule* Rule) const
{
	switch (Phase)
	{
	case ERollbackInteractionPhase::Idle:
	case ERollbackInteractionPhase::PairedActive:
	case ERollbackInteractionPhase::PairedFinish:
		return false;
	case ERollbackInteractionPhase::Startup:
	case ERollbackInteractionPhase::Active:
		if (Style == ERollbackInteractionStyle::PairedCarry)
		{
			return false;
		}
		return !(Rule && Rule->bAllowMovementDuringStartup);
	case ERollbackInteractionPhase::Holding:
	case ERollbackInteractionPhase::Throwing:
	case ERollbackInteractionPhase::Recovery:
	case ERollbackInteractionPhase::WhiffRecovery:
	case ERollbackInteractionPhase::TechRecovery:
		return true;
	default:
		return false;
	}
}

bool FRollbackInteractionSyncState::IsInPairedPhase() const
{
	return Phase == ERollbackInteractionPhase::Holding
		|| Phase == ERollbackInteractionPhase::Throwing
		|| Phase == ERollbackInteractionPhase::PairedActive
		|| Phase == ERollbackInteractionPhase::PairedFinish;
}

bool FRollbackInteractionSyncState::IsInPairedCarryActiveOrFinish() const
{
	return Phase == ERollbackInteractionPhase::PairedActive
		|| Phase == ERollbackInteractionPhase::PairedFinish;
}

void FRollbackInteractionSyncState::ResetInteraction()
{
	const uint32 SavedInput = LastInputSequence;
	TArray<FRollbackInteractionCompletion> SavedCompletions = MoveTemp(Completions);
	*this = FRollbackInteractionSyncState();
	LastInputSequence = SavedInput;
	Completions = MoveTemp(SavedCompletions);
}

void FRollbackInteractionSyncState::RecordCompletion(const uint32 Sequence, const int32 Frame, const uint32 TargetId, const uint8 InActionSlot)
{
	if (Sequence == 0 || Frame < 0 || TargetId == 0)
	{
		return;
	}

	if (Completions.ContainsByPredicate([Sequence](const FRollbackInteractionCompletion& Entry)
	{
		return Entry.Sequence == Sequence;
	}))
	{
		return;
	}

	if (Completions.Num() >= MaxStoredCompletions)
	{
		Completions.RemoveAt(0, Completions.Num() - MaxStoredCompletions + 1, EAllowShrinking::No);
	}

	FRollbackInteractionCompletion& NewEvent = Completions.AddDefaulted_GetRef();
	NewEvent.Sequence = Sequence;
	NewEvent.Frame = Frame;
	NewEvent.TargetCombatantId = TargetId;
	NewEvent.ActionSlot = InActionSlot;
}

uint64 FRollbackInteractionSyncState::ComposeDeterministicSessionId(
	const int32 InGrabFrame,
	const uint32 LeaderCombatantId,
	const uint32 InAttackSequence)
{
	const uint64 FramePart = static_cast<uint64>(FMath::Max(0, InGrabFrame)) & 0xFFFFFull;
	const uint64 LeaderPart = static_cast<uint64>(LeaderCombatantId) & 0xFFFFFFull;
	const uint64 SeqPart = static_cast<uint64>(InAttackSequence) & 0xFFFFFull;
	const uint64 Composed = (FramePart << 44) | (LeaderPart << 20) | SeqPart;
	return Composed != 0 ? Composed : 1ull;
}

FMoverDataStructBase* FRollbackInteractionSyncState::Clone() const
{
	return new FRollbackInteractionSyncState(*this);
}

bool FRollbackInteractionSyncState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);

	uint8 PhaseValue = static_cast<uint8>(Phase);
	uint8 StyleValue = static_cast<uint8>(Style);
	Ar << PhaseValue << StyleValue << ActionSlot;
	if (Ar.IsLoading())
	{
		Phase = static_cast<ERollbackInteractionPhase>(PhaseValue);
		Style = static_cast<ERollbackInteractionStyle>(StyleValue);
	}

	Ar << PhaseStartFrame << GrabFrame;
	Ar.SerializeBits(&bIsFollower, 1);
	Ar << PartnerCombatantId << ActiveSessionId << LastInputSequence << AttackSequence;
	Ar << Completions;
	Ar << Anchor << Forward << StartLocation << TargetLocation << TargetYaw;

	const bool bValidEnum = PhaseValue <= static_cast<uint8>(ERollbackInteractionPhase::TechRecovery)
		&& StyleValue <= static_cast<uint8>(ERollbackInteractionStyle::PairedCarry);
	const bool bValidCompletions = Completions.Num() <= MaxStoredCompletions
		&& !Completions.ContainsByPredicate([](const FRollbackInteractionCompletion& Event)
		{
			return Event.Sequence == 0 || Event.Frame < 0 || Event.TargetCombatantId == 0;
		});

	bOutSuccess = !Ar.IsError() && bValidEnum && bValidCompletions;
	return bOutSuccess;
}

UScriptStruct* FRollbackInteractionSyncState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FRollbackInteractionSyncState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FRollbackInteractionSyncState& Other = static_cast<const FRollbackInteractionSyncState&>(AuthorityState);

	if (Phase != Other.Phase
		|| Style != Other.Style
		|| ActionSlot != Other.ActionSlot
		|| PhaseStartFrame != Other.PhaseStartFrame
		|| GrabFrame != Other.GrabFrame
		|| bIsFollower != Other.bIsFollower
		|| PartnerCombatantId != Other.PartnerCombatantId
		|| ActiveSessionId != Other.ActiveSessionId
		|| LastInputSequence != Other.LastInputSequence
		|| AttackSequence != Other.AttackSequence
		|| Completions != Other.Completions)
	{
		return true;
	}

	if (Phase == ERollbackInteractionPhase::Idle)
	{
		return false;
	}

	return !Anchor.Equals(Other.Anchor, 2.0)
		|| !Forward.Equals(Other.Forward, 0.008)
		|| !StartLocation.Equals(Other.StartLocation, 5.0)
		|| !TargetLocation.Equals(Other.TargetLocation, 5.0)
		|| !FMath::IsNearlyEqual(TargetYaw, Other.TargetYaw, 2.0f);
}

void FRollbackInteractionSyncState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FRollbackInteractionSyncState&>(Pct >= 1.0f ? To : From);
}

void FRollbackInteractionSyncState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("Phase: %u | Style: %u | Slot: %u | StartFrame: %d | GrabFrame: %d | Follower: %d | Partner: %u | Session: %llu | Input: %u | Attack: %u | Completions: %d\n",
		static_cast<uint32>(Phase),
		static_cast<uint32>(Style),
		static_cast<uint32>(ActionSlot),
		PhaseStartFrame,
		GrabFrame,
		bIsFollower ? 1 : 0,
		PartnerCombatantId,
		ActiveSessionId,
		LastInputSequence,
		AttackSequence,
		Completions.Num());
}

FMoverDataStructBase* FRollbackInteractionLocalSimInput::Clone() const
{
	return new FRollbackInteractionLocalSimInput(*this);
}

UScriptStruct* FRollbackInteractionLocalSimInput::GetScriptStruct() const
{
	return StaticStruct();
}

bool FRollbackInteractionLocalSimInput::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	bOutSuccess = true;
	return true;
}

bool FRollbackInteractionLocalSimInput::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	return false;
}

void FRollbackInteractionLocalSimInput::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FRollbackInteractionLocalSimInput&>(Pct >= 1.0f ? To : From);
}

void FRollbackInteractionLocalSimInput::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("CombatantId: %u | Dead: %d | Rules: %d\n", CombatantId, bIsDeadOrDying ? 1 : 0, ActionRules.Num());
}

bool RollbackInteraction::IsNewerSequence(const uint32 Candidate, const uint32 Previous)
{
	return Candidate != 0 && (Previous == 0 || (Candidate != Previous && (Candidate - Previous) < 0x80000000u));
}

void RollbackInteraction::StepWorld(
	const int32 ServerFrame,
	const float StepMs,
	const TConstArrayView<FRollbackCombatantSnapshot> Snapshots,
	TMap<uint32, FRollbackCombatantStepResult>& OutResults)
{
	OutResults.Reset();
	if (ServerFrame < 0 || Snapshots.IsEmpty())
	{
		return;
	}

	// 1. 按稳定 CombatantId 升序整理全部合法角色，确保与线程调度顺序和数组传入顺序完全无关。
	TArray<int32, TInlineAllocator<16>> SortedIndices;
	SortedIndices.Reserve(Snapshots.Num());
	for (int32 RawIdx = 0; RawIdx < Snapshots.Num(); ++RawIdx)
	{
		if (Snapshots[RawIdx].CombatantId != 0)
		{
			SortedIndices.Add(RawIdx);
		}
	}
	SortedIndices.Sort([&Snapshots](const int32 A, const int32 B)
	{
		return Snapshots[A].CombatantId < Snapshots[B].CombatantId;
	});

	const int32 NumCombatants = SortedIndices.Num();
	TMap<uint32, int32> IdToSortedIdx;
	IdToSortedIdx.Reserve(NumCombatants);

	TArray<FRollbackCombatantStepResult, TInlineAllocator<16>> WorkingResults;
	WorkingResults.SetNum(NumCombatants);
	TArray<bool, TInlineAllocator<16>> bPressed;
	bPressed.Init(false, NumCombatants);
	TArray<uint8, TInlineAllocator<16>> PressedSlot;
	PressedSlot.Init(0, NumCombatants);
	TArray<bool, TInlineAllocator<16>> bHandled;
	bHandled.Init(false, NumCombatants);

	for (int32 Idx = 0; Idx < NumCombatants; ++Idx)
	{
		const FRollbackCombatantSnapshot& Snap = Snapshots[SortedIndices[Idx]];
		IdToSortedIdx.Add(Snap.CombatantId, Idx);

		FRollbackInteractionSyncState& State = WorkingResults[Idx].NextState;
		State = Snap.State;

		if (IsNewerSequence(Snap.Input.PressSequence, State.LastInputSequence))
		{
			bPressed[Idx] = true;
			PressedSlot[Idx] = Snap.Input.ActionSlot;
			State.LastInputSequence = Snap.Input.PressSequence;
		}

		if (!Snap.bAvailable || !IsFiniteVector(Snap.Location) || !IsFiniteVector(Snap.Forward) || !IsValidStateForFrame(State, ServerFrame))
		{
			if (State.IsInPairedCarryActiveOrFinish())
			{
				WorkingResults[Idx].bForceClearPairedMovement = true;
			}
			State.ResetInteraction();
			bHandled[Idx] = true;
		}
	}

	const float SafeStepMs = FMath::Max(StepMs, 1.0f);

	// 2. 先推进所有已成立的双人配对会话（以 Leader 视角统一裁决双端）。
	for (int32 LeaderIdx = 0; LeaderIdx < NumCombatants; ++LeaderIdx)
	{
		if (bHandled[LeaderIdx])
		{
			continue;
		}

		const FRollbackCombatantSnapshot& LeaderSnap = Snapshots[SortedIndices[LeaderIdx]];
		FRollbackCombatantStepResult& LeaderRes = WorkingResults[LeaderIdx];
		FRollbackInteractionSyncState& LeaderState = LeaderRes.NextState;
		if (!LeaderState.IsInPairedPhase() || LeaderState.bIsFollower)
		{
			continue;
		}

		const int32* FollowerIdxPtr = IdToSortedIdx.Find(LeaderState.PartnerCombatantId);
		const int32 FollowerIdx = FollowerIdxPtr ? *FollowerIdxPtr : INDEX_NONE;
		const FRollbackInteractionActionRule* LeaderRule = LeaderSnap.FindRule(LeaderState.ActionSlot);

		bool bValidPair = (FollowerIdx != INDEX_NONE && FollowerIdx != LeaderIdx && !bHandled[FollowerIdx] && LeaderRule && LeaderRule->IsValid());
		if (bValidPair)
		{
			const FRollbackInteractionSyncState& FollowerState = WorkingResults[FollowerIdx].NextState;
			bValidPair = FollowerState.bIsFollower
				&& FollowerState.Phase == LeaderState.Phase
				&& FollowerState.Style == LeaderState.Style
				&& FollowerState.GrabFrame == LeaderState.GrabFrame
				&& FollowerState.PhaseStartFrame == LeaderState.PhaseStartFrame
				&& FollowerState.AttackSequence == LeaderState.AttackSequence
				&& FollowerState.PartnerCombatantId == LeaderSnap.CombatantId
				&& FollowerState.ActiveSessionId == LeaderState.ActiveSessionId
				&& LeaderState.GrabFrame >= 0
				&& LeaderState.GrabFrame <= ServerFrame
				&& LeaderState.AttackSequence != 0;
		}

		if (!bValidPair)
		{
			if (LeaderState.IsInPairedCarryActiveOrFinish())
			{
				LeaderRes.bForceClearPairedMovement = true;
			}
			LeaderState.ResetInteraction();
			bHandled[LeaderIdx] = true;
			if (FollowerIdx != INDEX_NONE && !bHandled[FollowerIdx])
			{
				FRollbackCombatantStepResult& FollowerRes = WorkingResults[FollowerIdx];
				if (FollowerRes.NextState.IsInPairedCarryActiveOrFinish())
				{
					FollowerRes.bForceClearPairedMovement = true;
				}
				FollowerRes.NextState.ResetInteraction();
				bHandled[FollowerIdx] = true;
			}
			continue;
		}

		const FRollbackCombatantSnapshot& FollowerSnap = Snapshots[SortedIndices[FollowerIdx]];
		FRollbackCombatantStepResult& FollowerRes = WorkingResults[FollowerIdx];
		FRollbackInteractionSyncState& FollowerState = FollowerRes.NextState;
		bHandled[LeaderIdx] = true;
		bHandled[FollowerIdx] = true;

		if (LeaderState.Style == ERollbackInteractionStyle::Throw)
		{
			const int64 HeldFrames = ElapsedFrames(ServerFrame, LeaderState.GrabFrame);
			if (LeaderState.Phase == ERollbackInteractionPhase::Holding)
			{
				// 拆投窗口内受投方按下任意可拆投按键立即弹开。
				const FRollbackInteractionActionRule* FollowerPressedRule = bPressed[FollowerIdx] ? FollowerSnap.FindRule(PressedSlot[FollowerIdx]) : nullptr;
				const bool bVictimTechPressed = bPressed[FollowerIdx] && (!FollowerPressedRule || FollowerPressedRule->bCanBeTeched);
				if (LeaderRule->bCanBeTeched && HeldFrames < LeaderRule->TechFrames && bVictimTechPressed)
				{
					EnterTechRecoveryPair(ServerFrame, LeaderRule->TechPushbackDistance, LeaderSnap, FollowerSnap, LeaderState, FollowerState);
					continue;
				}

				if (HeldFrames >= LeaderRule->TechFrames)
				{
					const int32 ThrowStartFrame = LeaderState.GrabFrame + LeaderRule->TechFrames;
					BeginPhase(LeaderState, ERollbackInteractionPhase::Throwing, ThrowStartFrame);
					BeginPhase(FollowerState, ERollbackInteractionPhase::Throwing, ThrowStartFrame);
				}
			}

			const float AnchorYaw = static_cast<float>(LeaderState.Forward.Rotation().Yaw);
			const float AnimTimeSeconds = static_cast<float>(FMath::Max<int64>(0, HeldFrames)) * SafeStepMs * 0.001f;

			FVector LeaderDesiredLocation = LeaderState.Anchor;
			float LeaderDesiredYaw = AnchorYaw;
			FVector FollowerDesiredLocation = ComputeThrowRelativeWorldLocation(LeaderState.Anchor, LeaderState.Forward, LeaderRule->ThrowRelativeOffset);
			float FollowerDesiredYaw = static_cast<float>(FRotator::NormalizeAxis(AnchorYaw + LeaderRule->ThrowRelativeYawDegrees));

			const bool bSampledTrajectory = LeaderRule->bUseSceneRootMotionTrajectory
				&& LeaderRule->RootMotionTrajectory.IsValid();
			if (bSampledTrajectory)
			{
				FVector LeaderLocalLoc = FVector::ZeroVector;
				float LeaderLocalYaw = 0.0f;
				FVector FollowerLocalLoc = FVector::ZeroVector;
				float FollowerLocalYaw = 0.0f;
				if (LeaderRule->RootMotionTrajectory->SampleAtTime(
						AnimTimeSeconds,
						LeaderLocalLoc,
						LeaderLocalYaw,
						FollowerLocalLoc,
						FollowerLocalYaw))
				{
					LeaderDesiredLocation = ComputeThrowRelativeWorldLocation(LeaderState.Anchor, LeaderState.Forward, LeaderLocalLoc);
					LeaderDesiredYaw = static_cast<float>(FRotator::NormalizeAxis(AnchorYaw + LeaderLocalYaw));
					FollowerDesiredLocation = ComputeThrowRelativeWorldLocation(LeaderState.Anchor, LeaderState.Forward, FollowerLocalLoc);
					FollowerDesiredYaw = static_cast<float>(FRotator::NormalizeAxis(AnchorYaw + FollowerLocalYaw));
				}
			}

			if (LeaderState.Phase == ERollbackInteractionPhase::Holding)
			{
				const double Alpha = LeaderRule->TechFrames > 0
					? FMath::Clamp(static_cast<double>(HeldFrames) / static_cast<double>(LeaderRule->TechFrames), 0.0, 1.0)
					: 1.0;
				LeaderState.TargetLocation = FMath::Lerp(LeaderState.StartLocation, LeaderDesiredLocation, Alpha);
				LeaderState.TargetYaw = LeaderDesiredYaw;
				FollowerState.TargetLocation = FMath::Lerp(FollowerState.StartLocation, FollowerDesiredLocation, Alpha);
				FollowerState.TargetYaw = FollowerDesiredYaw;
			}
			else if (LeaderState.Phase == ERollbackInteractionPhase::Throwing)
			{
				const int64 ThrownFrames = ElapsedFrames(ServerFrame, LeaderState.PhaseStartFrame);
				const double Alpha = FMath::Clamp(static_cast<double>(ThrownFrames) / static_cast<double>(FMath::Max(1, LeaderRule->ExecuteFrames)), 0.0, 1.0);
				LeaderState.TargetLocation = LeaderDesiredLocation;
				LeaderState.TargetYaw = LeaderDesiredYaw;

				if (!bSampledTrajectory && LeaderRule->bUseThrowArc)
				{
					const FVector ArcEnd = LeaderState.Anchor + LeaderState.Forward * static_cast<double>(LeaderRule->ThrowDistance);
					FollowerState.TargetLocation = FMath::Lerp(FollowerDesiredLocation, ArcEnd, Alpha);
					FollowerState.TargetLocation.Z += 4.0 * Alpha * (1.0 - Alpha) * static_cast<double>(LeaderRule->ThrowHeight);
				}
				else
				{
					FollowerState.TargetLocation = FollowerDesiredLocation;
				}
				FollowerState.TargetYaw = FollowerDesiredYaw;

				if (ThrownFrames >= LeaderRule->ExecuteFrames)
				{
					LeaderState.RecordCompletion(LeaderState.AttackSequence, ServerFrame, FollowerSnap.CombatantId, LeaderState.ActionSlot);
					if (LeaderRule->RecoveryFrames > 0)
					{
						BeginPhase(LeaderState, ERollbackInteractionPhase::Recovery, ServerFrame);
						BeginPhase(FollowerState, ERollbackInteractionPhase::Recovery, ServerFrame);
					}
					else
					{
						LeaderState.ResetInteraction();
						FollowerState.ResetInteraction();
					}
				}
			}
		}
		else
		{
			// PairedCarry 样式：与 FPairedMovementSyncState 确定性同步生命周期（地空切换/贴墙/贴墙终结/松键甩飞）。
			const bool bPairedAlreadyEndedInternally = (LeaderSnap.PairedState.SessionId == 0
				&& LeaderSnap.PairedState.LastEndedSessionId == LeaderState.ActiveSessionId);
			if (bPairedAlreadyEndedInternally)
			{
				LeaderState.RecordCompletion(LeaderState.AttackSequence, ServerFrame, FollowerSnap.CombatantId, LeaderState.ActionSlot);
				LeaderState.ResetInteraction();
				FollowerState.ResetInteraction();
				LeaderRes.bEndPairedMovement = true;
				FollowerRes.bEndPairedMovement = true;
				continue;
			}

			const int64 Elapsed = ElapsedFrames(ServerFrame, LeaderState.GrabFrame);
			const int32 MaxDurationFrames = FMath::Max(1, FMath::RoundToInt(LeaderRule->PairedMotionParams.MaxDurationSeconds * 1000.0f / SafeStepMs));

			if (LeaderState.Phase == ERollbackInteractionPhase::PairedActive)
			{
				const bool bInputReleased = LeaderRule->bEndOnInputRelease && !LeaderSnap.Input.IsActionHeld(LeaderState.ActionSlot);
				const bool bTimedOut = Elapsed >= MaxDurationFrames;
				if (bInputReleased || bTimedOut)
				{
					if (LeaderSnap.PairedState.IsOnWall() && LeaderRule->PairedMotionParams.WallParams.bEnableWallFinish)
					{
						BeginPhase(LeaderState, ERollbackInteractionPhase::PairedFinish, ServerFrame);
						BeginPhase(FollowerState, ERollbackInteractionPhase::PairedFinish, ServerFrame);
						LeaderRes.bPromotePairedWallFinish = true;
						FollowerRes.bPromotePairedWallFinish = true;
						LeaderRes.ActiveRule = *LeaderRule;
						FollowerRes.ActiveRule = *LeaderRule;
					}
					else
					{
						LeaderState.RecordCompletion(LeaderState.AttackSequence, ServerFrame, FollowerSnap.CombatantId, LeaderState.ActionSlot);
						LeaderState.ResetInteraction();
						FollowerState.ResetInteraction();
						LeaderRes.bEndPairedMovement = true;
						FollowerRes.bEndPairedMovement = true;
					}
				}
			}
			else if (LeaderState.Phase == ERollbackInteractionPhase::PairedFinish)
			{
				const int32 FinishDurationFrames = FMath::Max(
					1,
					FMath::RoundToInt(LeaderRule->PairedMotionParams.WallParams.WallFinishDurationSeconds * 1000.0f / SafeStepMs));
				if (ElapsedFrames(ServerFrame, LeaderState.PhaseStartFrame) >= FinishDurationFrames)
				{
					LeaderState.RecordCompletion(LeaderState.AttackSequence, ServerFrame, FollowerSnap.CombatantId, LeaderState.ActionSlot);
					LeaderState.ResetInteraction();
					FollowerState.ResetInteraction();
					LeaderRes.bEndPairedMovement = true;
					FollowerRes.bEndPairedMovement = true;
				}
			}
		}
	}

	// 3. 清理失去搭档的孤立配对跟随方（如主导方掉线或销毁）。
	for (int32 Idx = 0; Idx < NumCombatants; ++Idx)
	{
		if (!bHandled[Idx] && WorkingResults[Idx].NextState.IsInPairedPhase())
		{
			if (WorkingResults[Idx].NextState.IsInPairedCarryActiveOrFinish())
			{
				WorkingResults[Idx].bForceClearPairedMovement = true;
			}
			WorkingResults[Idx].NextState.ResetInteraction();
			bHandled[Idx] = true;
		}
	}

	// 4. 推进所有未配对角色的单人状态机（Idle / Startup / Active / *Recovery）。
	for (int32 Idx = 0; Idx < NumCombatants; ++Idx)
	{
		if (bHandled[Idx])
		{
			continue;
		}
		AdvanceUnpairedCombatant(ServerFrame, bPressed[Idx], PressedSlot[Idx], Snapshots[SortedIndices[Idx]], WorkingResults[Idx].NextState);
	}

	// 5. 多角色 Active 抓取裁决：先找每个 Active 角色最近合法目标，再确定性处理互抓互拆与多抢一冲突。
	struct FGrabCandidate
	{
		int32 AttackerIdx = INDEX_NONE;
		int32 VictimIdx = INDEX_NONE;
		double DistSq2D = TNumericLimits<double>::Max();
	};

	TArray<int32, TInlineAllocator<16>> BestTargetIdx;
	BestTargetIdx.Init(INDEX_NONE, NumCombatants);
	TArray<FGrabCandidate, TInlineAllocator<16>> GrabCandidates;

	for (int32 AttackerIdx = 0; AttackerIdx < NumCombatants; ++AttackerIdx)
	{
		if (bHandled[AttackerIdx] || WorkingResults[AttackerIdx].NextState.Phase != ERollbackInteractionPhase::Active)
		{
			continue;
		}

		const FRollbackCombatantSnapshot& AttackerSnap = Snapshots[SortedIndices[AttackerIdx]];
		const FRollbackInteractionActionRule* Rule = AttackerSnap.FindRule(WorkingResults[AttackerIdx].NextState.ActionSlot);
		if (!Rule || !Rule->IsValid())
		{
			continue;
		}

		int32 ChosenVictim = INDEX_NONE;
		double ChosenDistSq = TNumericLimits<double>::Max();
		for (int32 VictimIdx = 0; VictimIdx < NumCombatants; ++VictimIdx)
		{
			if (VictimIdx == AttackerIdx || bHandled[VictimIdx])
			{
				continue;
			}

			double CandidateDistSq = TNumericLimits<double>::Max();
			if (CanGrabCandidate(*Rule, AttackerSnap, Snapshots[SortedIndices[VictimIdx]], WorkingResults[AttackerIdx].NextState, WorkingResults[VictimIdx].NextState, CandidateDistSq))
			{
				// 优先水平距离更近；等距时因遍历已按 CombatantId 升序，较小 ID 确定性胜出。
				if (CandidateDistSq + 1e-3 < ChosenDistSq)
				{
					ChosenDistSq = CandidateDistSq;
					ChosenVictim = VictimIdx;
				}
			}
		}

		if (ChosenVictim != INDEX_NONE)
		{
			BestTargetIdx[AttackerIdx] = ChosenVictim;
			GrabCandidates.Add({ AttackerIdx, ChosenVictim, ChosenDistSq });
		}
	}

	// 5a. 先处理双方互抓：任意一方支持拆投则双方直接进入 TechRecovery。
	TArray<bool, TInlineAllocator<16>> bClaimedInGrab;
	bClaimedInGrab.Init(false, NumCombatants);

	for (int32 Idx = 0; Idx < NumCombatants; ++Idx)
	{
		const int32 OtherIdx = BestTargetIdx[Idx];
		if (OtherIdx == INDEX_NONE || OtherIdx <= Idx || bClaimedInGrab[Idx] || bClaimedInGrab[OtherIdx])
		{
			continue;
		}
		if (BestTargetIdx[OtherIdx] == Idx)
		{
			const FRollbackCombatantSnapshot& FirstSnap = Snapshots[SortedIndices[Idx]];
			const FRollbackCombatantSnapshot& SecondSnap = Snapshots[SortedIndices[OtherIdx]];
			const FRollbackInteractionActionRule* FirstRule = FirstSnap.FindRule(WorkingResults[Idx].NextState.ActionSlot);
			const FRollbackInteractionActionRule* SecondRule = SecondSnap.FindRule(WorkingResults[OtherIdx].NextState.ActionSlot);
			const bool bEitherCanTech = (FirstRule && FirstRule->bCanBeTeched) || (SecondRule && SecondRule->bCanBeTeched);
			if (bEitherCanTech)
			{
				const float PushDist = FMath::Max(
					FirstRule ? FirstRule->TechPushbackDistance : 0.0f,
					SecondRule ? SecondRule->TechPushbackDistance : 0.0f);
				EnterTechRecoveryPair(ServerFrame, PushDist, FirstSnap, SecondSnap, WorkingResults[Idx].NextState, WorkingResults[OtherIdx].NextState);
				bClaimedInGrab[Idx] = true;
				bClaimedInGrab[OtherIdx] = true;
			}
		}
	}

	// 5b. 单向抓取按（水平距离升序，CombatantId 升序）确定性成立配对。
	GrabCandidates.Sort([&Snapshots, &SortedIndices](const FGrabCandidate& A, const FGrabCandidate& B)
	{
		if (!FMath::IsNearlyEqual(A.DistSq2D, B.DistSq2D, 1e-3))
		{
			return A.DistSq2D < B.DistSq2D;
		}
		return Snapshots[SortedIndices[A.AttackerIdx]].CombatantId < Snapshots[SortedIndices[B.AttackerIdx]].CombatantId;
	});

	for (const FGrabCandidate& Candidate : GrabCandidates)
	{
		const int32 AttackerIdx = Candidate.AttackerIdx;
		const int32 VictimIdx = Candidate.VictimIdx;
		if (bClaimedInGrab[AttackerIdx] || bClaimedInGrab[VictimIdx])
		{
			continue;
		}

		const FRollbackCombatantSnapshot& AttackerSnap = Snapshots[SortedIndices[AttackerIdx]];
		const FRollbackCombatantSnapshot& VictimSnap = Snapshots[SortedIndices[VictimIdx]];
		FRollbackCombatantStepResult& AttackerRes = WorkingResults[AttackerIdx];
		FRollbackCombatantStepResult& VictimRes = WorkingResults[VictimIdx];
		FRollbackInteractionSyncState& AttackerState = AttackerRes.NextState;
		FRollbackInteractionSyncState& VictimState = VictimRes.NextState;

		const FRollbackInteractionActionRule* Rule = AttackerSnap.FindRule(AttackerState.ActionSlot);
		if (!Rule || !Rule->IsValid())
		{
			continue;
		}

		bClaimedInGrab[AttackerIdx] = true;
		bClaimedInGrab[VictimIdx] = true;

		// 命中当帧受害者正好按下可拆投按键，或已处于普通投起手/有效阶段 -> 同帧互拆。
		const FRollbackInteractionActionRule* VictimPressedRule = bPressed[VictimIdx] ? VictimSnap.FindRule(PressedSlot[VictimIdx]) : nullptr;
		const FRollbackInteractionActionRule* VictimActiveRule = VictimSnap.FindRule(VictimState.ActionSlot);
		const bool bVictimStartingTechableThrow = (VictimState.Phase == ERollbackInteractionPhase::Startup || VictimState.Phase == ERollbackInteractionPhase::Active)
			&& VictimState.Style == ERollbackInteractionStyle::Throw
			&& (!VictimActiveRule || VictimActiveRule->bCanBeTeched);
		if (Rule->bCanBeTeched
			&& (bVictimStartingTechableThrow || (bPressed[VictimIdx] && (!VictimPressedRule || VictimPressedRule->bCanBeTeched))))
		{
			EnterTechRecoveryPair(ServerFrame, Rule->TechPushbackDistance, AttackerSnap, VictimSnap, AttackerState, VictimState);
			continue;
		}

		const uint64 SessionId = FRollbackInteractionSyncState::ComposeDeterministicSessionId(ServerFrame, AttackerSnap.CombatantId, AttackerState.AttackSequence);
		const uint32 AttackSeq = AttackerState.AttackSequence;
		const uint8 Slot = AttackerState.ActionSlot;

		if (Rule->Style == ERollbackInteractionStyle::Throw)
		{
			FVector ThrowForward = (VictimSnap.Location - AttackerSnap.Location).GetSafeNormal2D();
			if (ThrowForward.IsNearlyZero())
			{
				ThrowForward = ResolveHorizontalAimForward(AttackerSnap);
			}
			const FVector Anchor = AttackerSnap.Location;
			const ERollbackInteractionPhase InitialPairedPhase = (Rule->TechFrames > 0)
				? ERollbackInteractionPhase::Holding
				: ERollbackInteractionPhase::Throwing;
			const FVector VictimHoldTarget = ComputeThrowRelativeWorldLocation(Anchor, ThrowForward, Rule->ThrowRelativeOffset);
			const float AttackerYaw = static_cast<float>(ThrowForward.Rotation().Yaw);
			const float VictimYaw = static_cast<float>(FRotator::NormalizeAxis(AttackerYaw + Rule->ThrowRelativeYawDegrees));

			BeginPhase(AttackerState, InitialPairedPhase, ServerFrame);
			AttackerState.Style = ERollbackInteractionStyle::Throw;
			AttackerState.ActionSlot = Slot;
			AttackerState.GrabFrame = ServerFrame;
			AttackerState.bIsFollower = false;
			AttackerState.PartnerCombatantId = VictimSnap.CombatantId;
			AttackerState.ActiveSessionId = SessionId;
			AttackerState.AttackSequence = AttackSeq;
			AttackerState.Anchor = Anchor;
			AttackerState.Forward = ThrowForward;
			AttackerState.StartLocation = AttackerSnap.Location;
			AttackerState.TargetLocation = Anchor;
			AttackerState.TargetYaw = AttackerYaw;

			BeginPhase(VictimState, InitialPairedPhase, ServerFrame);
			VictimState.Style = ERollbackInteractionStyle::Throw;
			VictimState.ActionSlot = Slot;
			VictimState.GrabFrame = ServerFrame;
			VictimState.bIsFollower = true;
			VictimState.PartnerCombatantId = AttackerSnap.CombatantId;
			VictimState.ActiveSessionId = SessionId;
			VictimState.AttackSequence = AttackSeq;
			VictimState.Anchor = Anchor;
			VictimState.Forward = ThrowForward;
			VictimState.StartLocation = VictimSnap.Location;
			VictimState.TargetLocation = (Rule->TechFrames > 0) ? VictimSnap.Location : VictimHoldTarget;
			VictimState.TargetYaw = VictimYaw;
		}
		else
		{
			const FVector CarryForward = ResolveHorizontalAimForward(AttackerSnap);
			const FVector Anchor = AttackerSnap.Location;

			BeginPhase(AttackerState, ERollbackInteractionPhase::PairedActive, ServerFrame);
			AttackerState.Style = ERollbackInteractionStyle::PairedCarry;
			AttackerState.ActionSlot = Slot;
			AttackerState.GrabFrame = ServerFrame;
			AttackerState.bIsFollower = false;
			AttackerState.PartnerCombatantId = VictimSnap.CombatantId;
			AttackerState.ActiveSessionId = SessionId;
			AttackerState.AttackSequence = AttackSeq;
			AttackerState.Anchor = Anchor;
			AttackerState.Forward = CarryForward;
			AttackerState.StartLocation = AttackerSnap.Location;
			AttackerState.TargetLocation = AttackerSnap.Location;
			AttackerState.TargetYaw = static_cast<float>(CarryForward.Rotation().Yaw);

			BeginPhase(VictimState, ERollbackInteractionPhase::PairedActive, ServerFrame);
			VictimState.Style = ERollbackInteractionStyle::PairedCarry;
			VictimState.ActionSlot = Slot;
			VictimState.GrabFrame = ServerFrame;
			VictimState.bIsFollower = true;
			VictimState.PartnerCombatantId = AttackerSnap.CombatantId;
			VictimState.ActiveSessionId = SessionId;
			VictimState.AttackSequence = AttackSeq;
			VictimState.Anchor = Anchor;
			VictimState.Forward = CarryForward;
			VictimState.StartLocation = VictimSnap.Location;
			VictimState.TargetLocation = VictimSnap.Location;
			VictimState.TargetYaw = static_cast<float>(FRotator::NormalizeAxis(CarryForward.Rotation().Yaw + Rule->PairedMotionParams.FollowerRelativeYawDegrees));

			const auto PopulatePairedStartCmd = [Slot, AttackerId = AttackerSnap.CombatantId, VictimId = VictimSnap.CombatantId, CarryForward, Anchor, Vel = AttackerSnap.Velocity, Rule](FRollbackCombatantStepResult& OutCmd)
			{
				OutCmd.bStartPairedMovement = true;
				OutCmd.ActiveActionSlot = Slot;
				OutCmd.LeaderCombatantId = AttackerId;
				OutCmd.FollowerCombatantId = VictimId;
				OutCmd.InitialDirection = CarryForward;
				OutCmd.LeaderAnchorLocation = Anchor;
				OutCmd.LeaderAnchorVelocity = Vel;
				OutCmd.ActiveRule = *Rule;
			};

			PopulatePairedStartCmd(AttackerRes);
			PopulatePairedStartCmd(VictimRes);
		}
	}

	OutResults.Reserve(NumCombatants);
	for (int32 Idx = 0; Idx < NumCombatants; ++Idx)
	{
		OutResults.Add(Snapshots[SortedIndices[Idx]].CombatantId, MoveTemp(WorkingResults[Idx]));
	}
}
