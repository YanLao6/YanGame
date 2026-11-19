#include "Throw/ThrowSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowSimulationTypes)

namespace
{
	bool IsFiniteVector(const FVector& Value)
	{
		return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
	}

	bool IsPairedPhase(EThrowPhase Phase)
	{
		return Phase == EThrowPhase::Holding || Phase == EThrowPhase::Throwing;
	}

	int64 ElapsedFrames(int32 Frame, int32 StartFrame)
	{
		return static_cast<int64>(Frame) - StartFrame;
	}

	void BeginPhase(FThrowSyncState& State, EThrowPhase Phase, int32 Frame)
	{
		State.Phase = Phase;
		State.PhaseStartFrame = Frame;
	}

	bool IsValidState(const FThrowSyncState& State, int32 Frame)
	{
		return static_cast<uint8>(State.Phase) <= static_cast<uint8>(EThrowPhase::TechRecovery)
			&& (State.Phase == EThrowPhase::Idle || (State.PhaseStartFrame >= 0 && State.PhaseStartFrame <= Frame))
			&& IsFiniteVector(State.Anchor) && IsFiniteVector(State.Forward)
			&& IsFiniteVector(State.StartLocation) && IsFiniteVector(State.TargetLocation)
			&& FMath::IsFinite(State.TargetYaw);
	}

	void AdvanceUnpaired(const FThrowRules& Rules, int32 Frame, bool bPressed,
		const FThrowParticipantSnapshot& Snapshot, FThrowSyncState& State)
	{
		const int64 Elapsed = ElapsedFrames(Frame, State.PhaseStartFrame);
		switch (State.Phase)
		{
		case EThrowPhase::Idle:
			State.TargetLocation = Snapshot.Location;
			if (bPressed && Snapshot.bGrounded)
			{
				State.AttackSequence = State.LastInputSequence;
				State.StartLocation = Snapshot.Location;
				State.Anchor = Snapshot.Location;
				State.Forward = Snapshot.Forward.GetSafeNormal2D();
				State.TargetYaw = State.Forward.Rotation().Yaw;
				BeginPhase(State, EThrowPhase::Startup, Frame);
			}
			break;
		case EThrowPhase::Startup:
			if (Elapsed >= Rules.StartupFrames)
			{
				BeginPhase(State, EThrowPhase::Active, Frame);
			}
			break;
		case EThrowPhase::Active:
			if (Elapsed >= Rules.ActiveFrames)
			{
				BeginPhase(State, EThrowPhase::WhiffRecovery, Frame);
			}
			break;
		case EThrowPhase::Recovery:
		case EThrowPhase::WhiffRecovery:
		case EThrowPhase::TechRecovery:
		{
			const int32 Duration = State.Phase == EThrowPhase::Recovery ? Rules.RecoveryFrames
				: (State.Phase == EThrowPhase::WhiffRecovery ? Rules.WhiffRecoveryFrames : Rules.TechRecoveryFrames);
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

	bool CanGrab(const FThrowRules& Rules, const FThrowParticipantSnapshot& Attacker,
		const FThrowParticipantSnapshot& Victim, const FThrowSyncState& AttackState, const FThrowSyncState& VictimState)
	{
		const bool bVictimStarting = VictimState.Phase == EThrowPhase::Startup || VictimState.Phase == EThrowPhase::Active;
		const bool bGrabbablePhase = VictimState.Phase == EThrowPhase::Idle || bVictimStarting
			|| VictimState.Phase == EThrowPhase::WhiffRecovery || VictimState.Phase == EThrowPhase::Recovery;
		if (AttackState.Phase != EThrowPhase::Active || !bGrabbablePhase || (!Victim.bGrounded && !bVictimStarting))
		{
			return false;
		}
		const FVector Offset = Victim.Location - Attacker.Location;
		const FVector Direction = Attacker.Forward.GetSafeNormal2D();
		if (!IsFiniteVector(Offset) || Direction.IsNearlyZero()
			|| Offset.Size2D() > Rules.Range || FMath::Abs(Offset.Z) > Rules.MaxHeightDifference)
		{
			return false;
		}
		return Offset.IsNearlyZero() || Offset.SizeSquared2D() <= UE_SMALL_NUMBER
			|| FVector::DotProduct(Direction, Offset.GetSafeNormal2D()) >= FMath::Cos(FMath::DegreesToRadians(Rules.HalfAngleDegrees));
	}
}

bool FThrowRules::IsValid() const
{
	return StartupFrames >= 1 && StartupFrames <= 120 && ActiveFrames >= 1 && ActiveFrames <= 120
		&& TechFrames >= 1 && TechFrames <= 120 && ThrowFrames >= 1 && ThrowFrames <= 240
		&& RecoveryFrames >= 1 && RecoveryFrames <= 240 && WhiffRecoveryFrames >= 1 && WhiffRecoveryFrames <= 240
		&& TechRecoveryFrames >= 1 && TechRecoveryFrames <= 240
		&& FMath::IsFinite(Range) && Range >= 1.0f
		&& FMath::IsFinite(MaxHeightDifference) && MaxHeightDifference >= 0.0f
		&& FMath::IsFinite(HalfAngleDegrees) && HalfAngleDegrees >= 1.0f && HalfAngleDegrees <= 89.0f
		&& FMath::IsFinite(HoldSeparation) && HoldSeparation >= 1.0f
		&& FMath::IsFinite(ThrowDistance) && ThrowDistance >= 1.0f
		&& FMath::IsFinite(ThrowHeight) && ThrowHeight >= 0.0f;
}

FMoverDataStructBase* FThrowInputs::Clone() const
{
	return new FThrowInputs(*this);
}

bool FThrowInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	Ar << PressSequence;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

UScriptStruct* FThrowInputs::GetScriptStruct() const
{
	return StaticStruct();
}

bool FThrowInputs::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	return PressSequence != static_cast<const FThrowInputs&>(AuthorityState).PressSequence;
}

void FThrowInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	*this = static_cast<const FThrowInputs&>(Pct >= 1.0f ? To : From);
}

void FThrowInputs::Merge(const FMoverDataStructBase& From)
{
	const uint32 Candidate = static_cast<const FThrowInputs&>(From).PressSequence;
	if (ThrowSimulation::IsNewerSequence(Candidate, PressSequence))
	{
		PressSequence = Candidate;
	}
}

void FThrowInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("PressSequence: %u\n", PressSequence);
}

bool FThrowSyncState::IsMovementLocked() const
{
	return Phase != EThrowPhase::Idle;
}

void FThrowSyncState::ResetInteraction()
{
	const uint32 SavedInput = LastInputSequence;
	const uint32 SavedCompleted = CompletedSequence;
	const int32 SavedCompletionFrame = CompletionFrame;
	TArray<FThrowCompletion> SavedCompletions = MoveTemp(Completions);
	*this = FThrowSyncState();
	Completions = MoveTemp(SavedCompletions);
	LastInputSequence = SavedInput;
	CompletedSequence = SavedCompleted;
	CompletionFrame = SavedCompletionFrame;
}

FMoverDataStructBase* FThrowSyncState::Clone() const
{
	return new FThrowSyncState(*this);
}

bool FThrowSyncState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	uint8 PhaseValue = static_cast<uint8>(Phase);
	Ar << PhaseValue;
	if (Ar.IsLoading())
	{
		Phase = static_cast<EThrowPhase>(PhaseValue);
	}
	Ar << PhaseStartFrame << GrabFrame;
	Ar.SerializeBits(&bVictim, 1);
	Ar << LastInputSequence << AttackSequence << CompletedSequence << CompletionFrame;
	Ar << Completions;
	Ar << Anchor << Forward << StartLocation << TargetLocation << TargetYaw;
	bOutSuccess = !Ar.IsError() && PhaseValue <= static_cast<uint8>(EThrowPhase::TechRecovery)
		&& !Completions.ContainsByPredicate([](const FThrowCompletion& Event)
		{
			return Event.Sequence == 0 || Event.Frame < 0 || Event.TargetSlot < 0 || Event.TargetSlot > 1;
		});
	return bOutSuccess;
}

UScriptStruct* FThrowSyncState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FThrowSyncState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FThrowSyncState& Other = static_cast<const FThrowSyncState&>(AuthorityState);
	return Phase != Other.Phase || PhaseStartFrame != Other.PhaseStartFrame || GrabFrame != Other.GrabFrame
		|| bVictim != Other.bVictim || LastInputSequence != Other.LastInputSequence
		|| AttackSequence != Other.AttackSequence || CompletedSequence != Other.CompletedSequence
		|| CompletionFrame != Other.CompletionFrame || Completions != Other.Completions
		|| Anchor != Other.Anchor || Forward != Other.Forward
		|| StartLocation != Other.StartLocation || TargetLocation != Other.TargetLocation || TargetYaw != Other.TargetYaw;
}

void FThrowSyncState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	*this = static_cast<const FThrowSyncState&>(Pct >= 1.0f ? To : From);
}

void FThrowSyncState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("Phase: %u | PhaseStartFrame: %d | GrabFrame: %d | Victim: %d | Input: %u | Attack: %u | Completed: %u | CompletionFrame: %d\n",
		static_cast<uint32>(Phase), PhaseStartFrame, GrabFrame, bVictim, LastInputSequence, AttackSequence, CompletedSequence, CompletionFrame);
	for (const FThrowCompletion& Event : Completions)
	{
		Out.Appendf("Completion: %u | Frame: %d | TargetSlot: %d\n", Event.Sequence, Event.Frame, Event.TargetSlot);
	}
	Out.Appendf("Anchor: (%.3f,%.3f,%.3f) | Forward: (%.3f,%.3f,%.3f) | Start: (%.3f,%.3f,%.3f) | Target: (%.3f,%.3f,%.3f) | Yaw: %.3f\n",
		Anchor.X, Anchor.Y, Anchor.Z, Forward.X, Forward.Y, Forward.Z,
		StartLocation.X, StartLocation.Y, StartLocation.Z, TargetLocation.X, TargetLocation.Y, TargetLocation.Z, TargetYaw);
}

bool ThrowSimulation::IsNewerSequence(uint32 Candidate, uint32 Previous)
{
	// 半区间比较；0 不参与有效输入，首次输入可从任意非零序号开始。
	return Candidate != 0 && (Previous == 0 || (Candidate != Previous && (Candidate - Previous) < 0x80000000u));
}

void ThrowSimulation::StepPair(const FThrowRules& Rules, int32 ServerFrame,
	const FThrowParticipantSnapshot& First, const FThrowParticipantSnapshot& Second,
	FThrowSyncState& OutFirst, FThrowSyncState& OutSecond)
{
	// 先复制完整快照，允许输出直接引用调用方快照中的 State。
	const FThrowParticipantSnapshot Snapshots[2] = {First, Second};
	FThrowSyncState States[2] = {Snapshots[0].State, Snapshots[1].State};
	bool bPressed[2] = {};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		bPressed[Index] = IsNewerSequence(Snapshots[Index].Input.PressSequence, States[Index].LastInputSequence);
		if (bPressed[Index])
		{
			States[Index].LastInputSequence = Snapshots[Index].Input.PressSequence;
		}
	}

	const auto ResetPair = [&States]()
	{
		States[0].ResetInteraction();
		States[1].ResetInteraction();
	};
	const auto Simulate = [&]()
	{
		if (!Rules.IsValid() || ServerFrame < 0 || !Snapshots[0].bAvailable || !Snapshots[1].bAvailable
			|| Snapshots[0].FighterSlot < 0 || Snapshots[0].FighterSlot > 1
			|| Snapshots[1].FighterSlot != 1 - Snapshots[0].FighterSlot
			|| !IsFiniteVector(Snapshots[0].Location) || !IsFiniteVector(Snapshots[1].Location)
			|| !IsFiniteVector(Snapshots[0].Forward) || !IsFiniteVector(Snapshots[1].Forward)
			|| !IsValidState(States[0], ServerFrame) || !IsValidState(States[1], ServerFrame))
		{
			ResetPair();
			return;
		}

		if (IsPairedPhase(States[0].Phase) || IsPairedPhase(States[1].Phase))
		{
			if (States[0].Phase != States[1].Phase || States[0].GrabFrame != States[1].GrabFrame
				|| States[0].AttackSequence != States[1].AttackSequence || States[0].bVictim == States[1].bVictim
				|| States[0].PhaseStartFrame != States[1].PhaseStartFrame || States[0].GrabFrame < 0
				|| States[0].GrabFrame > ServerFrame || States[0].AttackSequence == 0
				|| States[0].Anchor != States[1].Anchor || States[0].Forward != States[1].Forward)
			{
				ResetPair();
				return;
			}
			const int32 VictimIndex = States[0].bVictim ? 0 : 1;
			const int64 HeldFrames = ElapsedFrames(ServerFrame, States[0].GrabFrame);
			if (States[0].Phase == EThrowPhase::Holding && HeldFrames < Rules.TechFrames && bPressed[VictimIndex])
			{
				for (FThrowSyncState& State : States)
				{
					BeginPhase(State, EThrowPhase::TechRecovery, ServerFrame);
				}
				return;
			}
			if (States[0].Phase == EThrowPhase::Holding && HeldFrames >= Rules.TechFrames)
			{
				for (FThrowSyncState& State : States)
				{
					BeginPhase(State, EThrowPhase::Throwing, State.GrabFrame + Rules.TechFrames);
				}
			}
			for (FThrowSyncState& State : States)
			{
				const FVector HoldTarget = State.Anchor + (State.bVictim ? State.Forward * Rules.HoldSeparation : FVector::ZeroVector);
				if (State.Phase == EThrowPhase::Holding)
				{
					const double Alpha = FMath::Clamp(static_cast<double>(HeldFrames) / Rules.TechFrames, 0.0, 1.0);
					State.TargetLocation = FMath::Lerp(State.StartLocation, HoldTarget, Alpha);
				}
				else
				{
					const int64 ThrownFrames = ElapsedFrames(ServerFrame, State.PhaseStartFrame);
					const double Alpha = FMath::Clamp(static_cast<double>(ThrownFrames) / Rules.ThrowFrames, 0.0, 1.0);
					const FVector End = State.Anchor + (State.bVictim ? State.Forward * Rules.ThrowDistance : FVector::ZeroVector);
					State.TargetLocation = FMath::Lerp(HoldTarget, End, Alpha);
					if (State.bVictim)
					{
						State.TargetLocation.Z += 4.0 * Alpha * (1.0 - Alpha) * Rules.ThrowHeight;
					}
					if (ThrownFrames >= Rules.ThrowFrames)
					{
						BeginPhase(State, EThrowPhase::Recovery, ServerFrame);
						if (!State.bVictim)
						{
							State.CompletedSequence = State.AttackSequence;
							State.CompletionFrame = ServerFrame;
							FThrowCompletion& Completion = State.Completions.AddDefaulted_GetRef();
							Completion.Sequence = State.AttackSequence;
							Completion.Frame = ServerFrame;
							Completion.TargetSlot = Snapshots[VictimIndex].FighterSlot;
						}
					}
				}
			}
			return;
		}

		for (int32 Index = 0; Index < 2; ++Index)
		{
			AdvanceUnpaired(Rules, ServerFrame, bPressed[Index], Snapshots[Index], States[Index]);
		}
		const bool bFirstHits = CanGrab(Rules, Snapshots[0], Snapshots[1], States[0], States[1]);
		const bool bSecondHits = CanGrab(Rules, Snapshots[1], Snapshots[0], States[1], States[0]);
		if (!bFirstHits && !bSecondHits)
		{
			return;
		}
		if ((bFirstHits && bSecondHits) || (bFirstHits && bPressed[1]) || (bSecondHits && bPressed[0]))
		{
			for (int32 Index = 0; Index < 2; ++Index)
			{
				States[Index].TargetLocation = Snapshots[Index].Location;
				States[Index].TargetYaw = Snapshots[Index].Forward.Rotation().Yaw;
				BeginPhase(States[Index], EThrowPhase::TechRecovery, ServerFrame);
			}
			return;
		}

		const int32 AttackerIndex = bFirstHits ? 0 : 1;
		const FVector Anchor = Snapshots[AttackerIndex].Location;
		const FVector Forward = Snapshots[AttackerIndex].Forward.GetSafeNormal2D();
		const uint32 AttackSequence = States[AttackerIndex].AttackSequence;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FThrowSyncState& State = States[Index];
			BeginPhase(State, EThrowPhase::Holding, ServerFrame);
			State.GrabFrame = ServerFrame;
			State.bVictim = Index != AttackerIndex;
			State.AttackSequence = AttackSequence;
			State.Anchor = Anchor;
			State.Forward = Forward;
			State.StartLocation = Snapshots[Index].Location;
			State.TargetLocation = State.StartLocation;
			State.TargetYaw = (State.bVictim ? -Forward : Forward).Rotation().Yaw;
		}
	};
	Simulate();
	OutFirst = States[0];
	OutSecond = States[1];
}
