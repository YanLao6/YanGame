#include "MoverMode/WallDrag/WallDragCarryTypes.h"

#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "Engine/World.h"
#include "MoverComponent.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "YanChaosMoverBackend.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragCarryTypes)

UE_DEFINE_GAMEPLAY_TAG(Mover_IsWallDragCarrying, "Mover.IsWallDragCarrying");

namespace
{
	double GetActorEventSchedulingDelaySeconds(const AActor* Actor)
	{
		if (!Actor)
		{
			return 0.0;
		}
		if (const UNetworkPhysicsSettingsComponent* Config = Actor->FindComponentByClass<UNetworkPhysicsSettingsComponent>())
		{
			return Config->GetSettings().GeneralSettings.EventSchedulingMinDelaySeconds;
		}
		return UPhysicsSettings::Get()->PhysicsPrediction.MaxSupportedLatencyPrediction;
	}

	UChaosMoverSimulation* FindLocalSimulation(const AActor* Owner)
	{
		UYanChaosMoverBackendComponent* Backend = Owner ? Owner->FindComponentByClass<UYanChaosMoverBackendComponent>() : nullptr;
		return IsValid(Backend) ? Backend->GetSimulation() : nullptr;
	}

	bool IsNetPhysicsReady(UNetworkPhysicsComponent* Physics)
	{
		return IsValid(Physics) && Physics->GetNetworkPhysicsComponent_Internal() != nullptr;
	}

	template <typename EffectType>
	bool SubmitInstantEffectForWallDrag(UMoverComponent& Mover, const EffectType& Effect, const int32 TargetServerFrame, const float ExtraDelaySeconds = 0.0f)
	{
		AActor* Owner = Mover.GetOwner();
		UWorld* World = Owner ? Owner->GetWorld() : nullptr;
		if (!IsValid(Owner) || !World || !Owner->HasAuthority())
		{
			return false;
		}

		const float SafeExtraDelay = FMath::Max(0.0f, ExtraDelaySeconds);
		const bool bNetworked = Owner->GetNetMode() != NM_Standalone;
		if (UNetworkPhysicsComponent* NetPhysics = Owner->FindComponentByClass<UNetworkPhysicsComponent>();
			bNetworked && IsNetPhysicsReady(NetPhysics))
		{
			FChaosMoverInstantMovementEffectAction Action;
			Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
			Action.Effect.InitializeAsScriptStruct(EffectType::StaticStruct(), reinterpret_cast<const uint8*>(&Effect));
			if (TargetServerFrame != INDEX_NONE)
			{
				const int32 LocalFrame = TargetServerFrame - UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(World);
				NetPhysics->EnqueueScheduledActionAtFrame_External(Action, /*SourceId=*/0u, LocalFrame, /*bReliable=*/true);
			}
			else
			{
				const float DelaySeconds = static_cast<float>(GetActorEventSchedulingDelaySeconds(Owner)) + SafeExtraDelay;
				NetPhysics->EnqueueScheduledAction_External(Action, /*SourceId=*/0u, DelaySeconds, /*bReliable=*/true);
			}
			return true;
		}

		if (!bNetworked)
		{
			if (UChaosMoverSimulation* Simulation = FindLocalSimulation(Owner); IsValid(Simulation))
			{
				const int32 Upcoming = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
				int32 ApplyFrame = TargetServerFrame != INDEX_NONE ? TargetServerFrame : Upcoming;
				if (TargetServerFrame == INDEX_NONE && SafeExtraDelay > 0.0f)
				{
					const FPhysScene_Chaos* Scene = World->GetPhysicsScene();
					const Chaos::FPBDRigidsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
					const double StepSeconds = (Solver && Solver->IsUsingFixedDt() && Solver->GetAsyncDeltaTime() > UE_SMALL_NUMBER)
						? Solver->GetAsyncDeltaTime()
						: (1.0 / 60.0);
					ApplyFrame = Upcoming + FMath::Max(1, FMath::CeilToInt32(static_cast<double>(SafeExtraDelay) / StepSeconds));
				}
				const FMoverSchedulingInfo Schedule(FMoverTime(Upcoming, 0.0), FMoverTime(ApplyFrame, 0.0), /*bIsFixedDt=*/true);
				Simulation->QueueInstantMovementEffect(FScheduledInstantMovementEffect(Schedule, MakeShared<EffectType>(Effect)));
				return true;
			}
			Mover.QueueInstantMovementEffect(FQueueInstantMovementEffectParams(MakeShared<EffectType>(Effect)));
			return true;
		}

		return false;
	}
}

bool FWallDragPairContactState::ShouldDisableContact(const FWallDragPairContactState& First, const FWallDragPairContactState& Second)
{
	if (First.SessionId == 0 || First.SessionId != Second.SessionId)
	{
		return false;
	}
	if (First.bHasRole && Second.bHasRole && First.bIsAttacker == Second.bIsAttacker)
	{
		return false;
	}
	return true;
}

FMoverDataStructBase* FWallDragPairContactState::Clone() const
{
	return new FWallDragPairContactState(*this);
}

UScriptStruct* FWallDragPairContactState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FWallDragPairContactState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	Ar << SessionId;
	Ar.SerializeBits(&bIsAttacker, 1);
	Ar.SerializeBits(&bHasRole, 1);
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

bool FWallDragPairContactState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FWallDragPairContactState& Other = static_cast<const FWallDragPairContactState&>(AuthorityState);
	return SessionId != Other.SessionId || bIsAttacker != Other.bIsAttacker || bHasRole != Other.bHasRole;
}

void FWallDragPairContactState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FWallDragPairContactState&>(Pct < 1.0f ? From : To);
}

void FWallDragPairContactState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("SessionId: %llu | IsAttacker: %d | HasRole: %d\n", SessionId, bIsAttacker ? 1 : 0, bHasRole ? 1 : 0);
}

bool FWallDragPairContactEffect::ApplyMovementEffect(FApplyMovementEffectParams& Params, FMoverSyncState& OutputState)
{
	FApplyMovementEffectParams_Async AsyncParams{};
	return ApplyMovementEffect_Async(AsyncParams, OutputState);
}

bool FWallDragPairContactEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState)
{
	if (bClear)
	{
		if (FWallDragPairContactState* State = OutputState.SyncStateCollection.FindMutableDataByType<FWallDragPairContactState>())
		{
			if (SessionId == 0 || State->SessionId == SessionId)
			{
				State->Clear();
				OutputState.SyncStateCollection.RemoveDataByType(FWallDragPairContactState::StaticStruct());
				return true;
			}
		}
		return false;
	}

	if (SessionId == 0)
	{
		return false;
	}

	FWallDragPairContactState& State = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FWallDragPairContactState>();
	State.SessionId = SessionId;
	State.bIsAttacker = bIsAttacker;
	State.bHasRole = bHasRole;
	return true;
}

FInstantMovementEffect* FWallDragPairContactEffect::Clone() const
{
	return new FWallDragPairContactEffect(*this);
}

void FWallDragPairContactEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	Ar << SessionId;
	Ar.SerializeBits(&bIsAttacker, 1);
	Ar.SerializeBits(&bHasRole, 1);
	Ar.SerializeBits(&bClear, 1);
}

UScriptStruct* FWallDragPairContactEffect::GetScriptStruct() const
{
	return StaticStruct();
}

void FWallDragCarryParams::NetSerialize(FArchive& Ar)
{
	Ar << CarrySpeed << CarryGravityScale << CarryAirControlRatio << MaxCarryTurnRateDegPerSec;
	Ar << MaxTotalSteerAngleDegrees << MaxPitchDegrees << MaxCarryDurationSeconds;
	Ar << VictimFollowMaxSpeed << VictimTurnRateDegrees << SnapshotExtrapolationMaxSeconds;
	Ar << VictimForwardOffset << VictimLateralOffset << VictimVerticalOffset << VictimYawOffsetFromDirection;
}

bool FWallDragCarryParams::operator==(const FWallDragCarryParams& Other) const
{
	return FMath::IsNearlyEqual(CarrySpeed, Other.CarrySpeed, 1e-2f)
		&& FMath::IsNearlyEqual(CarryGravityScale, Other.CarryGravityScale, 1e-3f)
		&& FMath::IsNearlyEqual(CarryAirControlRatio, Other.CarryAirControlRatio, 1e-3f)
		&& FMath::IsNearlyEqual(MaxCarryTurnRateDegPerSec, Other.MaxCarryTurnRateDegPerSec, 1e-2f)
		&& FMath::IsNearlyEqual(MaxTotalSteerAngleDegrees, Other.MaxTotalSteerAngleDegrees, 1e-2f)
		&& FMath::IsNearlyEqual(MaxPitchDegrees, Other.MaxPitchDegrees, 1e-2f)
		&& FMath::IsNearlyEqual(MaxCarryDurationSeconds, Other.MaxCarryDurationSeconds, 1e-3f)
		&& FMath::IsNearlyEqual(VictimFollowMaxSpeed, Other.VictimFollowMaxSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(VictimTurnRateDegrees, Other.VictimTurnRateDegrees, 1e-2f)
		&& FMath::IsNearlyEqual(SnapshotExtrapolationMaxSeconds, Other.SnapshotExtrapolationMaxSeconds, 1e-3f)
		&& FMath::IsNearlyEqual(VictimForwardOffset, Other.VictimForwardOffset, 1e-2f)
		&& FMath::IsNearlyEqual(VictimLateralOffset, Other.VictimLateralOffset, 1e-2f)
		&& FMath::IsNearlyEqual(VictimVerticalOffset, Other.VictimVerticalOffset, 1e-2f)
		&& FMath::IsNearlyEqual(VictimYawOffsetFromDirection, Other.VictimYawOffsetFromDirection, 1e-2f);
}

bool FWallDragCarrySyncState::IsActive(const double CurrentSimTimeMs) const
{
	return SessionId != 0
		&& Role != EWallDragCarryRole::None
		&& (ExpirationSimTimeMs <= 0.0 || CurrentSimTimeMs < ExpirationSimTimeMs);
}

FVector FWallDragCarrySyncState::ComputeExtrapolatedAnchor(const double CurrentSimTimeMs) const
{
	const double ExtrapolationSeconds = FMath::Clamp(
		(CurrentSimTimeMs - SnapshotSimTimeMs) * 0.001,
		0.0,
		static_cast<double>(FMath::Max(0.0f, Params.SnapshotExtrapolationMaxSeconds)));
	return TargetAnchorLocation + TargetAnchorVelocity * ExtrapolationSeconds;
}

void FWallDragCarrySyncState::Clear()
{
	SessionId = 0;
	Role = EWallDragCarryRole::None;
	UpdateSequence = 0;
	StartFrame = INDEX_NONE;
	StartSimTimeMs = 0.0;
	ExpirationSimTimeMs = 0.0;
	TargetAnchorVelocity = FVector::ZeroVector;
}

FMoverDataStructBase* FWallDragCarrySyncState::Clone() const
{
	return new FWallDragCarrySyncState(*this);
}

UScriptStruct* FWallDragCarrySyncState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FWallDragCarrySyncState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	uint8 RoleValue = static_cast<uint8>(Role);
	Ar << SessionId << RoleValue << UpdateSequence << StartFrame << StartSimTimeMs << ExpirationSimTimeMs;
	if (Ar.IsLoading())
	{
		Role = RoleValue <= static_cast<uint8>(EWallDragCarryRole::Victim)
			? static_cast<EWallDragCarryRole>(RoleValue)
			: EWallDragCarryRole::None;
	}
	Ar << InitialDirection << CurrentDirection << TargetAnchorLocation << TargetAnchorVelocity << SnapshotSimTimeMs << TargetFacingYaw;
	Params.NetSerialize(Ar);
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

bool FWallDragCarrySyncState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FWallDragCarrySyncState& Other = static_cast<const FWallDragCarrySyncState&>(AuthorityState);
	return SessionId != Other.SessionId
		|| Role != Other.Role
		|| UpdateSequence != Other.UpdateSequence
		|| StartFrame != Other.StartFrame
		|| !FMath::IsNearlyEqual(StartSimTimeMs, Other.StartSimTimeMs, 0.5)
		|| !FMath::IsNearlyEqual(ExpirationSimTimeMs, Other.ExpirationSimTimeMs, 0.5)
		|| !InitialDirection.Equals(Other.InitialDirection, 1e-2)
		|| !CurrentDirection.Equals(Other.CurrentDirection, 1e-2)
		|| !TargetAnchorLocation.Equals(Other.TargetAnchorLocation, 1.0)
		|| !TargetAnchorVelocity.Equals(Other.TargetAnchorVelocity, 5.0)
		|| !FMath::IsNearlyEqual(TargetFacingYaw, Other.TargetFacingYaw, 1.0f)
		|| !(Params == Other.Params);
}

void FWallDragCarrySyncState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FWallDragCarrySyncState&>(Pct < 1.0f ? From : To);
}

void FWallDragCarrySyncState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("SessionId: %llu | Role: %u | Seq: %u | StartMs: %.1f | ExpireMs: %.1f\n",
		SessionId, static_cast<uint32>(Role), UpdateSequence, StartSimTimeMs, ExpirationSimTimeMs);
}

bool FWallDragCarryControlEffect::ApplyMovementEffect(FApplyMovementEffectParams& ParamsIn, FMoverSyncState& OutputState)
{
	FApplyMovementEffectParams_Async AsyncParams{};
	AsyncParams.TimeStep = ParamsIn.TimeStep;
	return ApplyMovementEffect_Async(AsyncParams, OutputState);
}

bool FWallDragCarryControlEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ParamsIn, FMoverSyncState& OutputState)
{
	if (!ParamsIn.TimeStep)
	{
		return false;
	}

	if (bEndSession)
	{
		bool bChanged = false;
		if (FWallDragCarrySyncState* State = OutputState.SyncStateCollection.FindMutableDataByType<FWallDragCarrySyncState>())
		{
			if (SessionId == 0 || State->SessionId == SessionId)
			{
				State->Clear();
				OutputState.SyncStateCollection.RemoveDataByType(FWallDragCarrySyncState::StaticStruct());
				bChanged = true;
			}
		}
		if (bClearPairContactOnEnd)
		{
			if (FWallDragPairContactState* Contact = OutputState.SyncStateCollection.FindMutableDataByType<FWallDragPairContactState>())
			{
				if (SessionId == 0 || Contact->SessionId == SessionId)
				{
					Contact->Clear();
					OutputState.SyncStateCollection.RemoveDataByType(FWallDragPairContactState::StaticStruct());
					bChanged = true;
				}
			}
		}
		return bChanged;
	}

	if (SessionId == 0 || Role == EWallDragCarryRole::None || UpdateSequence == 0)
	{
		return false;
	}

	FWallDragCarrySyncState& State = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FWallDragCarrySyncState>();
	const bool bSameSession = (State.SessionId == SessionId && State.Role == Role);
	if (bSameSession && UpdateSequence <= State.UpdateSequence)
	{
		return false;
	}

	const double NowSimTimeMs = ParamsIn.TimeStep->BaseSimTimeMs;
	const FVector SafeInitDir = InitialDirection.GetSafeNormal().IsNearlyZero() ? FVector::ForwardVector : InitialDirection.GetSafeNormal();

	if (!bSameSession)
	{
		State.SessionId = SessionId;
		State.Role = Role;
		State.StartFrame = StartFrame != INDEX_NONE ? StartFrame : ParamsIn.TimeStep->ServerFrame;
		State.StartSimTimeMs = NowSimTimeMs;
		State.ExpirationSimTimeMs = NowSimTimeMs + static_cast<double>(FMath::Max(0.05f, Params.MaxCarryDurationSeconds)) * 1000.0;
		State.InitialDirection = SafeInitDir;
		State.CurrentDirection = SafeInitDir;

		/*
		 * 消除 WallDrag 触发 CAS 前后“慢速转身/磨叽动作”的三项协同优化：
		 * 1. 快速朝向对齐：不在 ApplyMovementEffect_Async 中直接篡改 FMoverDefaultSyncState（否则会与底层 Chaos 刚体脱节触发持续回滚抖动），
		 *    改为在 Carry/Carried 运动模式中通过安全高角速度（1800°/s + 0.5° 死区）平滑快速转正，并由 64 帧按 ServerFrame 索引的同 Solver 环形缓冲零延迟耦合位置；
		 * 2. CAS 蒙太奇起播/离场快切：在 MoverContextualAnimSceneActorComponent 外源轨迹模式下起播直接置满权重、
		 *    离场按 0.05s 短混出结束，消除默认 0.25s 混入/混出拖尾；
		 * 3. 网络调度延迟调优（资产侧可选）：BaseCharacterNetworkPhysicsSettings_DA 未覆写 EventSchedulingMinDelaySeconds
		 *    时默认 0.3s，可在资产中下调至 0.12s~0.15s 以进一步缩短按下技能到双端同步进 CAS 的起手空档。
		 */
	}

	State.UpdateSequence = UpdateSequence;
	State.Params = Params;
	State.TargetAnchorLocation = TargetAnchorLocation;
	State.TargetAnchorVelocity = TargetAnchorVelocity;
	State.SnapshotSimTimeMs = NowSimTimeMs;
	State.TargetFacingYaw = TargetFacingYaw;

	FWallDragPairContactState& Contact = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FWallDragPairContactState>();
	Contact.SessionId = SessionId;
	Contact.bIsAttacker = (Role == EWallDragCarryRole::Attacker);
	Contact.bHasRole = true;
	return true;
}

FInstantMovementEffect* FWallDragCarryControlEffect::Clone() const
{
	return new FWallDragCarryControlEffect(*this);
}

void FWallDragCarryControlEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	uint8 RoleValue = static_cast<uint8>(Role);
	Ar << SessionId << RoleValue << UpdateSequence << StartFrame;
	if (Ar.IsLoading())
	{
		Role = RoleValue <= static_cast<uint8>(EWallDragCarryRole::Victim)
			? static_cast<EWallDragCarryRole>(RoleValue)
			: EWallDragCarryRole::None;
	}
	Ar.SerializeBits(&bEndSession, 1);
	Ar.SerializeBits(&bClearPairContactOnEnd, 1);
	Ar << InitialDirection << TargetAnchorLocation << TargetAnchorVelocity << TargetFacingYaw;
	Params.NetSerialize(Ar);
}

UScriptStruct* FWallDragCarryControlEffect::GetScriptStruct() const
{
	return StaticStruct();
}

FString FWallDragCarryControlEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("WallDragCarryControl Session=%llu Role=%u End=%d Seq=%u"),
		SessionId, static_cast<uint32>(Role), bEndSession ? 1 : 0, UpdateSequence);
}

namespace UE::YanMover::WallDrag
{
	bool ComputeSynchronizedStartFrame(UWorld* World, const AActor* Attacker, const AActor* Victim, int32& OutServerFrame, double& OutStepMs)
	{
		OutServerFrame = INDEX_NONE;
		OutStepMs = 0.0;
		if (!World || !IsValid(Attacker))
		{
			return false;
		}

		const FPhysScene_Chaos* Scene = World->GetPhysicsScene();
		const Chaos::FPBDRigidsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
		const double StepSeconds = (Solver && Solver->IsUsingFixedDt()) ? Solver->GetAsyncDeltaTime() : 0.0;
		const int32 UpcomingFrame = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
		if (UpcomingFrame == INDEX_NONE)
		{
			return false;
		}

		const bool bNetworked = Attacker->GetNetMode() != NM_Standalone;
		if (bNetworked && StepSeconds <= UE_SMALL_NUMBER)
		{
			return false;
		}

		const double MaxDelaySeconds = bNetworked
			? FMath::Max(GetActorEventSchedulingDelaySeconds(Attacker), GetActorEventSchedulingDelaySeconds(Victim))
			: 0.0;
		const int32 DelayFrames = bNetworked
			? FMath::Max(1, FMath::CeilToInt32(MaxDelaySeconds / StepSeconds))
			: 0;

		OutServerFrame = UpcomingFrame + DelayFrames;
		OutStepMs = StepSeconds * 1000.0;
		return true;
	}

	bool SubmitCarryControlEffect(UMoverComponent& Mover, const FWallDragCarryControlEffect& Effect, const int32 TargetServerFrame)
	{
		return SubmitInstantEffectForWallDrag(Mover, Effect, TargetServerFrame);
	}

	bool SubmitPairContactEffect(UMoverComponent& Mover, const FWallDragPairContactEffect& Effect, const int32 TargetServerFrame, const float ExtraDelaySeconds)
	{
		return SubmitInstantEffectForWallDrag(Mover, Effect, TargetServerFrame, ExtraDelaySeconds);
	}
}
