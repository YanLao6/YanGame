#include "PairedMovement/PairedMovementTypes.h"

#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "YanChaosMoverBackend.h"

#include <atomic>

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedMovementTypes)

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementTypes, Log, All);

namespace PairedMovementTags
{
	UE_DEFINE_GAMEPLAY_TAG(Ability_ShinjukuShowdown_PairedMovement, "Ability.ShinjukuShowdown.PairedMovement");
	UE_DEFINE_GAMEPLAY_TAG(InputTag_ShinjukuShowdown_PairedMovement, "InputTag.ShinjukuShowdown.PairedMovement");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement, "Mover.ShinjukuShowdown.PairedMovement");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement_Leader, "Mover.ShinjukuShowdown.PairedMovement.Leader");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement_Follower, "Mover.ShinjukuShowdown.PairedMovement.Follower");
}

namespace
{
	std::atomic<uint64> GPairedMovementSessionCounter{ 1 };

	double GetActorRttSeconds(const AActor* Actor)
	{
		if (!Actor)
		{
			return 0.0;
		}
		if (const UNetConnection* NetConn = Actor->GetNetConnection())
		{
			const double SmoothedRtt = (NetConn->PacketRoundTripSampleCount > 0) ? NetConn->SmoothedPacketRoundTripSeconds : 0.0;
			return FMath::Max(SmoothedRtt, static_cast<double>(NetConn->AvgLag));
		}
		return 0.0;
	}

	double GetActorSchedulingDelaySeconds(const AActor* Actor)
	{
		if (!Actor)
		{
			return 0.0;
		}
		double BaseDelay = UPhysicsSettings::Get()->PhysicsPrediction.MaxSupportedLatencyPrediction;
		if (const UNetworkPhysicsSettingsComponent* Settings = Actor->FindComponentByClass<UNetworkPhysicsSettingsComponent>())
		{
			BaseDelay = Settings->GetSettings().GeneralSettings.EventSchedulingMinDelaySeconds;
		}
		return PairedMovementMath::ComputeSafeActionDelaySeconds(BaseDelay, GetActorRttSeconds(Actor));
	}

	UChaosMoverSimulation* FindLocalChaosSimulation(const AActor* Owner)
	{
		UYanChaosMoverBackendComponent* Backend = Owner ? Owner->FindComponentByClass<UYanChaosMoverBackendComponent>() : nullptr;
		return IsValid(Backend) ? Backend->GetSimulation() : nullptr;
	}

	bool IsNetworkPhysicsReady(UNetworkPhysicsComponent* NetPhysics)
	{
		return IsValid(NetPhysics) && NetPhysics->GetNetworkPhysicsComponent_Internal() != nullptr;
	}
}

void FPairedMovementMotionParams::NetSerialize(FArchive& Ar)
{
	Ar << ForwardSpeed << PlayerControlRatio << ControlAcceleration << MaxTurnRateDegPerSec;
	Ar.SerializeBits(&bAllowBackwardSlowdown, 1);
	Ar << MinForwardSpeedRatio << MaxDurationSeconds;
	Ar << FollowerRelativeOffset << FollowerRelativeYawDegrees << FollowerMaxTrackingSpeed << FollowerTurnRateDegPerSec;
}

bool FPairedMovementMotionParams::operator==(const FPairedMovementMotionParams& Other) const
{
	return FMath::IsNearlyEqual(ForwardSpeed, Other.ForwardSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(PlayerControlRatio, Other.PlayerControlRatio, 1e-3f)
		&& FMath::IsNearlyEqual(ControlAcceleration, Other.ControlAcceleration, 1e-1f)
		&& FMath::IsNearlyEqual(MaxTurnRateDegPerSec, Other.MaxTurnRateDegPerSec, 1e-2f)
		&& bAllowBackwardSlowdown == Other.bAllowBackwardSlowdown
		&& FMath::IsNearlyEqual(MinForwardSpeedRatio, Other.MinForwardSpeedRatio, 1e-3f)
		&& FMath::IsNearlyEqual(MaxDurationSeconds, Other.MaxDurationSeconds, 1e-3f)
		&& FollowerRelativeOffset.Equals(Other.FollowerRelativeOffset, 1e-1)
		&& FMath::IsNearlyEqual(FollowerRelativeYawDegrees, Other.FollowerRelativeYawDegrees, 1e-2f)
		&& FMath::IsNearlyEqual(FollowerMaxTrackingSpeed, Other.FollowerMaxTrackingSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(FollowerTurnRateDegPerSec, Other.FollowerTurnRateDegPerSec, 1e-2f);
}

bool FPairedMovementSyncState::IsActiveAt(const int32 CurrentServerFrame, const double CurrentSimTimeMs) const
{
	if (SessionId == 0 || Role == EPairedMovementRole::None)
	{
		return false;
	}
	if (ExpirationServerFrame != INDEX_NONE && CurrentServerFrame != INDEX_NONE)
	{
		return CurrentServerFrame < ExpirationServerFrame;
	}
	return ExpirationSimTimeMs <= 0.0 || CurrentSimTimeMs < ExpirationSimTimeMs;
}

bool FPairedMovementSyncState::IsActive(const FMoverTimeStep& TimeStep) const
{
	return IsActiveAt(TimeStep.ServerFrame, TimeStep.BaseSimTimeMs);
}

bool FPairedMovementSyncState::IsComplementaryPair(
	const FPairedMovementSyncState& First,
	const FPairedMovementSyncState& Second,
	const int32 CurrentServerFrame,
	const double CurrentSimTimeMs)
{
	if (!First.IsActiveAt(CurrentServerFrame, CurrentSimTimeMs) || !Second.IsActiveAt(CurrentServerFrame, CurrentSimTimeMs))
	{
		return false;
	}
	return First.SessionId == Second.SessionId && First.Role != Second.Role;
}

bool FPairedMovementSyncState::IsComplementaryPair(
	const FPairedMovementSyncState& First,
	const FPairedMovementSyncState& Second,
	const FMoverTimeStep& TimeStep)
{
	return IsComplementaryPair(First, Second, TimeStep.ServerFrame, TimeStep.BaseSimTimeMs);
}

void FPairedMovementSyncState::Clear()
{
	SessionId = 0;
	Role = EPairedMovementRole::None;
	GroundModeName = NAME_None;
	AirModeName = NAME_None;
	ExitModeName = NAME_None;
	StartServerFrame = INDEX_NONE;
	ExpirationServerFrame = INDEX_NONE;
	StartSimTimeMs = 0.0;
	ExpirationSimTimeMs = 0.0;
	TravelDirection = FVector::ForwardVector;
	FallbackAnchorLocation = FVector::ZeroVector;
	FallbackAnchorVelocity = FVector::ZeroVector;
	FallbackFacingYaw = 0.0f;
}

FMoverDataStructBase* FPairedMovementSyncState::Clone() const
{
	return new FPairedMovementSyncState(*this);
}

UScriptStruct* FPairedMovementSyncState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FPairedMovementSyncState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);
	uint8 RoleValue = static_cast<uint8>(Role);
	Ar << SessionId << RoleValue << GroundModeName << AirModeName << ExitModeName;
	if (Ar.IsLoading())
	{
		Role = RoleValue <= static_cast<uint8>(EPairedMovementRole::Follower)
			? static_cast<EPairedMovementRole>(RoleValue)
			: EPairedMovementRole::None;
	}
	Ar << StartServerFrame << ExpirationServerFrame << TravelDirection;
	if (StartServerFrame == INDEX_NONE)
	{
		Ar << StartSimTimeMs << ExpirationSimTimeMs;
	}
	else if (Ar.IsLoading())
	{
		StartSimTimeMs = 0.0;
		ExpirationSimTimeMs = 0.0;
	}
	Ar << FallbackAnchorLocation << FallbackAnchorVelocity << FallbackFacingYaw << LastEndedSessionId;
	Params.NetSerialize(Ar);
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

bool FPairedMovementSyncState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FPairedMovementSyncState& Other = static_cast<const FPairedMovementSyncState&>(AuthorityState);
	const bool bUseFrameTimeline = (StartServerFrame != INDEX_NONE || Other.StartServerFrame != INDEX_NONE);
	const bool bTimelineMismatch = bUseFrameTimeline
		? (StartServerFrame != Other.StartServerFrame || ExpirationServerFrame != Other.ExpirationServerFrame)
		: (!FMath::IsNearlyEqual(StartSimTimeMs, Other.StartSimTimeMs, 0.5)
			|| !FMath::IsNearlyEqual(ExpirationSimTimeMs, Other.ExpirationSimTimeMs, 0.5));

	return SessionId != Other.SessionId
		|| Role != Other.Role
		|| GroundModeName != Other.GroundModeName
		|| AirModeName != Other.AirModeName
		|| ExitModeName != Other.ExitModeName
		|| bTimelineMismatch
		|| !TravelDirection.Equals(Other.TravelDirection, 1e-2)
		|| !FallbackAnchorLocation.Equals(Other.FallbackAnchorLocation, 1.0)
		|| !FallbackAnchorVelocity.Equals(Other.FallbackAnchorVelocity, 5.0)
		|| !FMath::IsNearlyEqual(FallbackFacingYaw, Other.FallbackFacingYaw, 1.0f)
		|| !(Params == Other.Params);
}

void FPairedMovementSyncState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FPairedMovementSyncState&>(Pct < 1.0f ? From : To);
}

void FPairedMovementSyncState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("SessionId: %llu | Role: %u | Ground: %s | Air: %s | Dir: (%.2f, %.2f)\n",
		SessionId,
		static_cast<uint32>(Role),
		TCHAR_TO_ANSI(*GroundModeName.ToString()),
		TCHAR_TO_ANSI(*AirModeName.ToString()),
		TravelDirection.X,
		TravelDirection.Y);
}

bool FPairedMovementControlEffect::ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState)
{
	FApplyMovementEffectParams_Async AsyncParams{};
	AsyncParams.TimeStep = ApplyEffectParams.TimeStep;
	return ApplyMovementEffect_Async(AsyncParams, OutputState);
}

bool FPairedMovementControlEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	if (!ApplyEffectParams.TimeStep)
	{
		return false;
	}

	if (bEndSession)
	{
		if (FPairedMovementSyncState* Existing = OutputState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
		{
			if (Existing->SessionId != 0 && (SessionId == 0 || Existing->SessionId == SessionId))
			{
				const uint64 EndedSessionId = Existing->SessionId;
				const EPairedMovementRole EndedRole = Existing->Role;
				Existing->Clear();
				Existing->LastEndedSessionId = EndedSessionId;
				// 保留持久同步状态槽位仅清空字段（严禁 RemoveDataByType），确保 FMoverStateMachine::UpdateWorkingStateFromSyncState
				// 同帧将失效态覆盖回 WorkingSubstepStartData，使 ExitCheck 在同一物理帧立即切出配对模式。

				FVector PriorVel = FVector::ZeroVector;
				FVector ExitVel = FVector::ZeroVector;
				if (FMoverDefaultSyncState* DefaultSync = OutputState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
				{
					PriorVel = DefaultSync->GetVelocity_WorldSpace();
					// 清除协同推进残留水平速度与意图，避免切回 Walking 时带着高速惯性滑步触发一段行走动画。
					ExitVel = FVector(0.0, 0.0, FMath::Min(0.0, PriorVel.Z));
					DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
					DefaultSync->SetTransforms_WorldSpace(
						DefaultSync->GetLocation_WorldSpace(),
						DefaultSync->GetOrientation_WorldSpace(),
						ExitVel,
						FVector::ZeroVector,
						DefaultSync->GetMovementBase(),
						DefaultSync->GetMovementBaseBoneName());
				}

				UE_LOGF(LogPairedMovementTypes, Log,
					"FPairedMovementControlEffect END applied. Frame=%d Resim=%d SessionId=%llu Role=%u PriorVel=(%.1f,%.1f,%.1f) ExitVel=(%.1f,%.1f,%.1f)",
					ApplyEffectParams.TimeStep->ServerFrame,
					ApplyEffectParams.TimeStep->bIsResimulating ? 1 : 0,
					EndedSessionId,
					static_cast<uint32>(EndedRole),
					PriorVel.X, PriorVel.Y, PriorVel.Z,
					ExitVel.X, ExitVel.Y, ExitVel.Z);
				return true;
			}
		}
		return false;
	}

	if (SessionId == 0 || Role == EPairedMovementRole::None)
	{
		return false;
	}

	FVector SafeHorizDir = InitialDirection.GetSafeNormal2D();
	if (SafeHorizDir.IsNearlyZero())
	{
		SafeHorizDir = FVector::ForwardVector;
	}

	const double NowSimTimeMs = ApplyEffectParams.TimeStep->BaseSimTimeMs;
	const int32 NowServerFrame = ApplyEffectParams.TimeStep->ServerFrame;
	const double DurationSeconds = static_cast<double>(FMath::Max(0.05f, Params.MaxDurationSeconds));
	const double StepSeconds = (ApplyEffectParams.TimeStep->StepMs > UE_SMALL_NUMBER)
		? (static_cast<double>(ApplyEffectParams.TimeStep->StepMs) * 0.001)
		: (1.0 / 60.0);
	const int32 DurationFrames = FMath::Max(1, FMath::CeilToInt32(DurationSeconds / StepSeconds));

	FPairedMovementSyncState& State = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FPairedMovementSyncState>();
	State.SessionId = SessionId;
	if (State.LastEndedSessionId == SessionId)
	{
		State.LastEndedSessionId = 0;
	}
	State.Role = Role;
	State.GroundModeName = GroundModeName;
	State.AirModeName = AirModeName;
	State.ExitModeName = ExitModeName;
	State.StartServerFrame = NowServerFrame;
	State.ExpirationServerFrame = (NowServerFrame != INDEX_NONE) ? (NowServerFrame + DurationFrames) : INDEX_NONE;
	State.StartSimTimeMs = NowSimTimeMs;
	State.ExpirationSimTimeMs = NowSimTimeMs + DurationSeconds * 1000.0;
	State.TravelDirection = SafeHorizDir;
	State.FallbackAnchorLocation = InitialAnchorLocation;
	State.FallbackAnchorVelocity = InitialAnchorVelocity;
	State.FallbackFacingYaw = InitialFacingYaw;
	State.Params = Params;

	UE_LOGF(LogPairedMovementTypes, Log,
		"FPairedMovementControlEffect START applied. Frame=%d Resim=%d SessionId=%llu Role=%u StartFrame=%d ExpFrame=%d LocalSimMs=%.1f",
		NowServerFrame,
		ApplyEffectParams.TimeStep->bIsResimulating ? 1 : 0,
		SessionId,
		static_cast<uint32>(Role),
		State.StartServerFrame,
		State.ExpirationServerFrame,
		NowSimTimeMs);
	return true;
}

FInstantMovementEffect* FPairedMovementControlEffect::Clone() const
{
	return new FPairedMovementControlEffect(*this);
}

void FPairedMovementControlEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	uint8 RoleValue = static_cast<uint8>(Role);
	Ar << SessionId << RoleValue;
	if (Ar.IsLoading())
	{
		Role = RoleValue <= static_cast<uint8>(EPairedMovementRole::Follower)
			? static_cast<EPairedMovementRole>(RoleValue)
			: EPairedMovementRole::None;
	}
	Ar.SerializeBits(&bEndSession, 1);
	Ar << GroundModeName << AirModeName << ExitModeName;
	Ar << InitialDirection << InitialAnchorLocation << InitialAnchorVelocity << InitialFacingYaw;
	Params.NetSerialize(Ar);
}

UScriptStruct* FPairedMovementControlEffect::GetScriptStruct() const
{
	return StaticStruct();
}

FString FPairedMovementControlEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("PairedMovementControl Session=%llu Role=%u End=%d"),
		SessionId, static_cast<uint32>(Role), bEndSession ? 1 : 0);
}

bool FPairedMovementActivationTargetData::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << TargetServerFrame;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

namespace PairedMovementMath
{
	void ComputeControlledHorizontalStep(
		const FVector& CurrentDirection,
		const FVector& MoveInputWorld,
		const FPairedMovementMotionParams& Params,
		const float DeltaSeconds,
		FVector& OutNextDirection,
		FVector& OutHorizontalVelocity)
	{
		FVector SafeDir = CurrentDirection.GetSafeNormal2D();
		if (SafeDir.IsNearlyZero())
		{
			SafeDir = FVector::ForwardVector;
		}

		const double ForwardSpeed = static_cast<double>(FMath::Max(50.0f, Params.ForwardSpeed));
		if (DeltaSeconds <= UE_SMALL_NUMBER)
		{
			OutNextDirection = SafeDir;
			OutHorizontalVelocity = SafeDir * ForwardSpeed;
			return;
		}

		const FVector HorizInput = FVector(MoveInputWorld.X, MoveInputWorld.Y, 0.0).GetClampedToMaxSize(1.0);
		const double ControlRatio = static_cast<double>(FMath::Clamp(Params.PlayerControlRatio, 0.0f, 1.0f));
		const double EffectiveAccel = static_cast<double>(FMath::Max(0.0f, Params.ControlAcceleration)) * ControlRatio;

		if (HorizInput.IsNearlyZero() || EffectiveAccel <= UE_SMALL_NUMBER)
		{
			OutNextDirection = SafeDir;
			OutHorizontalVelocity = SafeDir * ForwardSpeed;
			return;
		}

		// 类 Falling 空中控制模型：在主推进速度基础上叠加受 PlayerControlRatio 缩放的水平加速度。
		const double ForwardInputDot = FVector::DotProduct(HorizInput, SafeDir);
		const FVector LateralInput = HorizInput - SafeDir * ForwardInputDot;
		const FVector EffectiveInput = Params.bAllowBackwardSlowdown ? HorizInput : LateralInput;

		const FVector BaseVelocity = SafeDir * ForwardSpeed;
		const FVector CombinedVelocity = BaseVelocity + EffectiveInput * (EffectiveAccel * static_cast<double>(DeltaSeconds));

		FVector NextDir = CombinedVelocity.GetSafeNormal2D();
		if (NextDir.IsNearlyZero() || FVector::DotProduct(NextDir, SafeDir) <= 0.0)
		{
			NextDir = SafeDir;
		}
		NextDir.Z = 0.0;

		double TargetSpeed = ForwardSpeed;
		if (Params.bAllowBackwardSlowdown && ForwardInputDot < 0.0)
		{
			const double MinSpeed = ForwardSpeed * static_cast<double>(FMath::Clamp(Params.MinForwardSpeedRatio, 0.1f, 1.0f));
			TargetSpeed = FMath::Clamp(CombinedVelocity.Size2D(), MinSpeed, ForwardSpeed);
		}

		OutNextDirection = NextDir;
		OutHorizontalVelocity = NextDir * TargetSpeed;
		OutHorizontalVelocity.Z = 0.0;
	}

	void ComputeFollowerAnchor(
		const FVector& LeaderLocation,
		const FVector& LeaderVelocity,
		const FVector& LeaderDirection,
		const bool bLeaderAlreadyTickedThisFrame,
		const FPairedMovementMotionParams& Params,
		const float DeltaSeconds,
		FVector& OutLeaderEndLocation,
		FVector& OutAnchorLocation,
		float& OutTargetFacingYaw)
	{
		FVector SafeDir = LeaderDirection.GetSafeNormal2D();
		if (SafeDir.IsNearlyZero())
		{
			SafeDir = LeaderVelocity.GetSafeNormal2D();
		}
		if (SafeDir.IsNearlyZero())
		{
			SafeDir = FVector::ForwardVector;
		}

		const FVector EffectiveVelocity = (LeaderVelocity.SizeSquared() > 100.0)
			? LeaderVelocity
			: (SafeDir * static_cast<double>(FMath::Max(50.0f, Params.ForwardSpeed)));

		OutLeaderEndLocation = bLeaderAlreadyTickedThisFrame
			? LeaderLocation
			: (LeaderLocation + EffectiveVelocity * static_cast<double>(FMath::Max(DeltaSeconds, 0.0f)));

		// UE 左手坐标系：Right = Up x Forward。
		const FVector RightDir = FVector::CrossProduct(FVector::UpVector, SafeDir).GetSafeNormal();
		OutAnchorLocation = OutLeaderEndLocation
			+ SafeDir * Params.FollowerRelativeOffset.X
			+ RightDir * Params.FollowerRelativeOffset.Y
			+ FVector::UpVector * Params.FollowerRelativeOffset.Z;

		OutTargetFacingYaw = static_cast<float>(FRotator::NormalizeAxis(
			SafeDir.Rotation().Yaw + static_cast<double>(Params.FollowerRelativeYawDegrees)));
	}

	float ComputeYawRateDegrees(
		const float CurrentYaw,
		const float TargetYaw,
		const float MaxTurnRateDegPerSec,
		const float DeltaSeconds,
		const float DeadzoneDegrees)
	{
		if (DeltaSeconds <= UE_SMALL_NUMBER)
		{
			return 0.0f;
		}
		const float DeltaYaw = FRotator::NormalizeAxis(TargetYaw - CurrentYaw);
		if (FMath::Abs(DeltaYaw) < DeadzoneDegrees)
		{
			return 0.0f;
		}
		const float SafeMaxRate = FMath::Max(1.0f, MaxTurnRateDegPerSec);
		return FMath::Clamp(DeltaYaw / DeltaSeconds, -SafeMaxRate, SafeMaxRate);
	}

	double ComputeSafeActionDelaySeconds(const double BaseMinDelaySeconds, const double MaxParticipantRttSeconds)
	{
		// 服务端下发 Action 到远端客户端耗时 RTT/2，客户端前瞻领先量约等于 RTT/2 + 输入缓冲/网络抖动（~0.14s）；
		// 调度延迟覆盖 RTT + 0.14s 可保证 Action 在客户端尚未模拟到目标帧前抵达，避免漏执行并触发大幅回滚。
		constexpr double NetworkLeadAndJitterMarginSeconds = 0.14;
		constexpr double MaxAllowedDelaySeconds = 1.0;

		double EffectiveDelay = FMath::Max(0.0, BaseMinDelaySeconds);
		if (MaxParticipantRttSeconds > 0.0)
		{
			EffectiveDelay = FMath::Max(EffectiveDelay, MaxParticipantRttSeconds + NetworkLeadAndJitterMarginSeconds);
		}
		return FMath::Clamp(EffectiveDelay, 0.0, MaxAllowedDelaySeconds);
	}
}

namespace UE::PairedMovement
{
	uint64 AllocateSessionId()
	{
		uint64 NextId = GPairedMovementSessionCounter.fetch_add(1, std::memory_order_relaxed);
		if (NextId == 0)
		{
			NextId = GPairedMovementSessionCounter.fetch_add(1, std::memory_order_relaxed);
		}
		return NextId;
	}

	bool ComputeSynchronizedStartFrame(UWorld* World, const AActor* Leader, const AActor* Follower, int32& OutServerFrame, double& OutStepMs)
	{
		OutServerFrame = INDEX_NONE;
		OutStepMs = 0.0;
		if (!World || !IsValid(Leader))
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

		const bool bNetworked = Leader->GetNetMode() != NM_Standalone;
		if (bNetworked && StepSeconds <= UE_SMALL_NUMBER)
		{
			return false;
		}

		const double MaxDelaySeconds = bNetworked
			? FMath::Max(GetActorSchedulingDelaySeconds(Leader), GetActorSchedulingDelaySeconds(Follower))
			: 0.0;
		const int32 DelayFrames = bNetworked
			? FMath::Max(1, FMath::CeilToInt32(MaxDelaySeconds / StepSeconds))
			: 0;

		OutServerFrame = UpcomingFrame + DelayFrames;
		OutStepMs = StepSeconds * 1000.0;

		UE_LOGF(LogPairedMovementTypes, Log,
			"ComputeSynchronizedStartFrame: Upcoming=%d DelayFrames=%d TargetFrame=%d DelayMs=%.1f LeaderRttMs=%.1f FollowerRttMs=%.1f StepMs=%.2f",
			UpcomingFrame,
			DelayFrames,
			OutServerFrame,
			MaxDelaySeconds * 1000.0,
			GetActorRttSeconds(Leader) * 1000.0,
			GetActorRttSeconds(Follower) * 1000.0,
			OutStepMs);
		return true;
	}

	bool SubmitControlEffect(UMoverComponent& Mover, const FPairedMovementControlEffect& Effect, const int32 TargetServerFrame)
	{
		AActor* Owner = Mover.GetOwner();
		UWorld* World = Owner ? Owner->GetWorld() : nullptr;
		if (!IsValid(Owner) || !World || !Owner->HasAuthority())
		{
			return false;
		}

		const bool bNetworked = Owner->GetNetMode() != NM_Standalone;
		if (UNetworkPhysicsComponent* NetPhysics = Owner->FindComponentByClass<UNetworkPhysicsComponent>();
			bNetworked && IsNetworkPhysicsReady(NetPhysics))
		{
			FChaosMoverInstantMovementEffectAction Action;
			Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
			Action.Effect.InitializeAsScriptStruct(FPairedMovementControlEffect::StaticStruct(), reinterpret_cast<const uint8*>(&Effect));
			if (TargetServerFrame != INDEX_NONE)
			{
				const int32 LocalFrame = TargetServerFrame - UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(World);
				NetPhysics->EnqueueScheduledActionAtFrame_External(Action, /*SourceId=*/0u, LocalFrame, /*bReliable=*/true);
			}
			else
			{
				const float DelaySeconds = static_cast<float>(GetActorSchedulingDelaySeconds(Owner));
				NetPhysics->EnqueueScheduledAction_External(Action, /*SourceId=*/0u, DelaySeconds, /*bReliable=*/true);
			}
			return true;
		}

		if (!bNetworked)
		{
			if (UChaosMoverSimulation* Simulation = FindLocalChaosSimulation(Owner); IsValid(Simulation))
			{
				const int32 Upcoming = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
				const int32 ApplyFrame = (TargetServerFrame != INDEX_NONE) ? TargetServerFrame : Upcoming;
				const FMoverSchedulingInfo Schedule(FMoverTime(Upcoming, 0.0), FMoverTime(ApplyFrame, 0.0), /*bIsFixedDt=*/true);
				Simulation->QueueInstantMovementEffect(FScheduledInstantMovementEffect(Schedule, MakeShared<FPairedMovementControlEffect>(Effect)));
				return true;
			}
			Mover.QueueInstantMovementEffect(FQueueInstantMovementEffectParams(MakeShared<FPairedMovementControlEffect>(Effect)));
			return true;
		}

		return false;
	}
}
