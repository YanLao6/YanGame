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
	UE_DEFINE_GAMEPLAY_TAG(Ability_ShinjukuShowdown_GojoRedClamp, "Ability.ShinjukuShowdown.GojoRedClamp");
	UE_DEFINE_GAMEPLAY_TAG(InputTag_ShinjukuShowdown_GojoRedClamp, "InputTag.ShinjukuShowdown.GojoRedClamp");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement, "Mover.ShinjukuShowdown.PairedMovement");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement_Leader, "Mover.ShinjukuShowdown.PairedMovement.Leader");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement_Follower, "Mover.ShinjukuShowdown.PairedMovement.Follower");
	UE_DEFINE_GAMEPLAY_TAG(Mover_ShinjukuShowdown_PairedMovement_Wall, "Mover.ShinjukuShowdown.PairedMovement.Wall");
	UE_DEFINE_GAMEPLAY_TAG(Camera_Shot_ShinjukuShowdown_PairedMovement_WallFinish, "Camera.Shot.ShinjukuShowdown.PairedMovement.WallFinish");
	UE_DEFINE_GAMEPLAY_TAG(Camera_Shot_ShinjukuShowdown_GojoRedClamp_Closeup, "Camera.Shot.ShinjukuShowdown.GojoRedClamp.Closeup");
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

void FPairedWallDragParams::NetSerialize(FArchive& Ar)
{
	Ar.SerializeBits(&bEnableWallDrag, 1);
	Ar.SerializeBits(&bEndSessionOnWallExit, 1);
	Ar.SerializeBits(&bEnableWallFinish, 1);
	Ar.SerializeBits(&bInvertWallVerticalSteer, 1);
	Ar << WallDetectDistanceCm << WallProbeRadiusCm << WallMaxNormalZ << WallMaxApproachDot;
	Ar << WallMinSpeed << WallMaxSpeed << WallAcceleration << WallControlRatio << WallControlAcceleration << MaxWallPitchDegrees;
	Ar << WallStandOffClearanceCm << WallStandOffCorrectionSpeed << WallMaintainProbeExtraCm << MaxWallTurnDegreesPerStep;
	Ar << WallLoseContactGraceFrames << WallReenterCooldownFrames << WallFinishDurationSeconds;
	Ar << LeftWallFollowerOffset << LeftWallFollowerYawDegrees;
	Ar << RightWallFollowerOffset << RightWallFollowerYawDegrees;
}

bool FPairedWallDragParams::operator==(const FPairedWallDragParams& Other) const
{
	return bEnableWallDrag == Other.bEnableWallDrag
		&& bEndSessionOnWallExit == Other.bEndSessionOnWallExit
		&& bEnableWallFinish == Other.bEnableWallFinish
		&& bInvertWallVerticalSteer == Other.bInvertWallVerticalSteer
		&& FMath::IsNearlyEqual(WallDetectDistanceCm, Other.WallDetectDistanceCm, 1e-1f)
		&& FMath::IsNearlyEqual(WallProbeRadiusCm, Other.WallProbeRadiusCm, 1e-1f)
		&& FMath::IsNearlyEqual(WallMaxNormalZ, Other.WallMaxNormalZ, 1e-3f)
		&& FMath::IsNearlyEqual(WallMaxApproachDot, Other.WallMaxApproachDot, 1e-3f)
		&& FMath::IsNearlyEqual(WallMinSpeed, Other.WallMinSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(WallMaxSpeed, Other.WallMaxSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(WallAcceleration, Other.WallAcceleration, 1e-1f)
		&& FMath::IsNearlyEqual(WallControlRatio, Other.WallControlRatio, 1e-3f)
		&& FMath::IsNearlyEqual(WallControlAcceleration, Other.WallControlAcceleration, 1e-1f)
		&& FMath::IsNearlyEqual(MaxWallPitchDegrees, Other.MaxWallPitchDegrees, 1e-2f)
		&& FMath::IsNearlyEqual(WallStandOffClearanceCm, Other.WallStandOffClearanceCm, 1e-2f)
		&& FMath::IsNearlyEqual(WallStandOffCorrectionSpeed, Other.WallStandOffCorrectionSpeed, 1e-1f)
		&& FMath::IsNearlyEqual(WallMaintainProbeExtraCm, Other.WallMaintainProbeExtraCm, 1e-1f)
		&& FMath::IsNearlyEqual(MaxWallTurnDegreesPerStep, Other.MaxWallTurnDegreesPerStep, 1e-2f)
		&& WallLoseContactGraceFrames == Other.WallLoseContactGraceFrames
		&& WallReenterCooldownFrames == Other.WallReenterCooldownFrames
		&& FMath::IsNearlyEqual(WallFinishDurationSeconds, Other.WallFinishDurationSeconds, 1e-3f)
		&& LeftWallFollowerOffset.Equals(Other.LeftWallFollowerOffset, 1e-1)
		&& FMath::IsNearlyEqual(LeftWallFollowerYawDegrees, Other.LeftWallFollowerYawDegrees, 1e-2f)
		&& RightWallFollowerOffset.Equals(Other.RightWallFollowerOffset, 1e-1)
		&& FMath::IsNearlyEqual(RightWallFollowerYawDegrees, Other.RightWallFollowerYawDegrees, 1e-2f);
}

void FPairedFollowerLaunchParams::NetSerialize(FArchive& Ar)
{
	Ar.SerializeBits(&bEnableFollowerExitLaunch, 1);
	Ar.SerializeBits(&bInheritPriorSpeed, 1);
	Ar << ExtraLaunchSpeed << LaunchUpwardBoost << WallOutwardBoost << MaxLaunchSpeed << LeaderExitVelocityScale;
}

bool FPairedFollowerLaunchParams::operator==(const FPairedFollowerLaunchParams& Other) const
{
	return bEnableFollowerExitLaunch == Other.bEnableFollowerExitLaunch
		&& bInheritPriorSpeed == Other.bInheritPriorSpeed
		&& FMath::IsNearlyEqual(ExtraLaunchSpeed, Other.ExtraLaunchSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(LaunchUpwardBoost, Other.LaunchUpwardBoost, 1e-2f)
		&& FMath::IsNearlyEqual(WallOutwardBoost, Other.WallOutwardBoost, 1e-2f)
		&& FMath::IsNearlyEqual(MaxLaunchSpeed, Other.MaxLaunchSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(LeaderExitVelocityScale, Other.LeaderExitVelocityScale, 1e-3f);
}

void FPairedMovementMotionParams::NetSerialize(FArchive& Ar)
{
	Ar << GroundMinSpeed << GroundMaxSpeed << GroundAcceleration << PlayerControlRatio << ControlAcceleration << MaxTurnRateDegPerSec << TurnInterpSpeed;
	Ar.SerializeBits(&bAllowBackwardSlowdown, 1);
	Ar << MinForwardSpeedRatio << MaxDurationSeconds;
	Ar << FollowerRelativeOffset << FollowerRelativeYawDegrees << FollowerMaxTrackingSpeed << FollowerTurnRateDegPerSec << FollowerTurnInterpSpeed;
	WallParams.NetSerialize(Ar);
	FollowerLaunchParams.NetSerialize(Ar);
}

bool FPairedMovementMotionParams::operator==(const FPairedMovementMotionParams& Other) const
{
	return FMath::IsNearlyEqual(GroundMinSpeed, Other.GroundMinSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(GroundMaxSpeed, Other.GroundMaxSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(GroundAcceleration, Other.GroundAcceleration, 1e-1f)
		&& FMath::IsNearlyEqual(PlayerControlRatio, Other.PlayerControlRatio, 1e-3f)
		&& FMath::IsNearlyEqual(ControlAcceleration, Other.ControlAcceleration, 1e-1f)
		&& FMath::IsNearlyEqual(MaxTurnRateDegPerSec, Other.MaxTurnRateDegPerSec, 1e-2f)
		&& FMath::IsNearlyEqual(TurnInterpSpeed, Other.TurnInterpSpeed, 1e-2f)
		&& bAllowBackwardSlowdown == Other.bAllowBackwardSlowdown
		&& FMath::IsNearlyEqual(MinForwardSpeedRatio, Other.MinForwardSpeedRatio, 1e-3f)
		&& FMath::IsNearlyEqual(MaxDurationSeconds, Other.MaxDurationSeconds, 1e-3f)
		&& FollowerRelativeOffset.Equals(Other.FollowerRelativeOffset, 1e-1)
		&& FMath::IsNearlyEqual(FollowerRelativeYawDegrees, Other.FollowerRelativeYawDegrees, 1e-2f)
		&& FMath::IsNearlyEqual(FollowerMaxTrackingSpeed, Other.FollowerMaxTrackingSpeed, 1e-2f)
		&& FMath::IsNearlyEqual(FollowerTurnRateDegPerSec, Other.FollowerTurnRateDegPerSec, 1e-2f)
		&& FMath::IsNearlyEqual(FollowerTurnInterpSpeed, Other.FollowerTurnInterpSpeed, 1e-2f)
		&& WallParams == Other.WallParams
		&& FollowerLaunchParams == Other.FollowerLaunchParams;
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

bool FPairedMovementSyncState::TryPromoteToWallFinish(
	const int32 InStartServerFrame,
	const double InStartSimTimeMs,
	const float StepMs,
	const float FinishDurationSeconds)
{
	if (SessionId == 0 || Role == EPairedMovementRole::None || Phase == EPairedMovementPhase::WallFinish || !IsOnWall())
	{
		return false;
	}

	const double SafeDurationSeconds = static_cast<double>(FinishDurationSeconds);
	if (SafeDurationSeconds <= UE_SMALL_NUMBER)
	{
		return false;
	}

	const double SafeStepSeconds = (StepMs > UE_SMALL_NUMBER)
		? (static_cast<double>(StepMs) * 0.001)
		: (1.0 / 60.0);
	const int32 DurationFrames = FMath::Max(1, FMath::CeilToInt32(SafeDurationSeconds / SafeStepSeconds));

	Phase = EPairedMovementPhase::WallFinish;
	WallFinishStartServerFrame = InStartServerFrame;
	WallLoseContactFrames = 0;
	ExpirationServerFrame = (InStartServerFrame != INDEX_NONE) ? (InStartServerFrame + DurationFrames) : INDEX_NONE;
	ExpirationSimTimeMs = InStartSimTimeMs + SafeDurationSeconds * 1000.0;
	return true;
}

void FPairedMovementSyncState::Clear()
{
	SessionId = 0;
	Role = EPairedMovementRole::None;
	GroundModeName = NAME_None;
	AirModeName = NAME_None;
	WallModeName = NAME_None;
	ExitModeName = NAME_None;
	WallState = EPairedWallState::None;
	Phase = EPairedMovementPhase::Active;
	WallFinishStartServerFrame = INDEX_NONE;
	WallNormal = FVector::ZeroVector;
	WallLoseContactFrames = 0;
	WallReenterCooldownFrames = 0;
	StartServerFrame = INDEX_NONE;
	ExpirationServerFrame = INDEX_NONE;
	StartSimTimeMs = 0.0;
	ExpirationSimTimeMs = 0.0;
	TravelDirection = FVector::ForwardVector;
	CurrentSpeed = 0.0f;
	bLastExitLaunched = false;
	bLeaderStationary = false;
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
	uint8 WallStateValue = static_cast<uint8>(WallState);
	uint8 PhaseValue = static_cast<uint8>(Phase);
	Ar << SessionId << RoleValue << WallStateValue << PhaseValue << GroundModeName << AirModeName << WallModeName << ExitModeName;
	if (Ar.IsLoading())
	{
		Role = RoleValue <= static_cast<uint8>(EPairedMovementRole::Follower)
			? static_cast<EPairedMovementRole>(RoleValue)
			: EPairedMovementRole::None;
		WallState = WallStateValue <= static_cast<uint8>(EPairedWallState::RightWall)
			? static_cast<EPairedWallState>(WallStateValue)
			: EPairedWallState::None;
		Phase = PhaseValue <= static_cast<uint8>(EPairedMovementPhase::WallFinish)
			? static_cast<EPairedMovementPhase>(PhaseValue)
			: EPairedMovementPhase::Active;
	}
	Ar << WallFinishStartServerFrame << WallNormal << WallLoseContactFrames << WallReenterCooldownFrames;
	Ar << StartServerFrame << ExpirationServerFrame << TravelDirection << CurrentSpeed;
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
	Ar.SerializeBits(&bLastExitLaunched, 1);
	Ar.SerializeBits(&bLeaderStationary, 1);
	Params.NetSerialize(Ar);
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

bool FPairedMovementSyncState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FPairedMovementSyncState& Other = static_cast<const FPairedMovementSyncState&>(AuthorityState);
	const bool bUseFrameTimeline = (StartServerFrame != INDEX_NONE || Other.StartServerFrame != INDEX_NONE);
	const bool bTimelineMismatch = bUseFrameTimeline
		? (StartServerFrame != Other.StartServerFrame
			|| ExpirationServerFrame != Other.ExpirationServerFrame
			|| WallFinishStartServerFrame != Other.WallFinishStartServerFrame)
		: (!FMath::IsNearlyEqual(StartSimTimeMs, Other.StartSimTimeMs, 0.5)
			|| !FMath::IsNearlyEqual(ExpirationSimTimeMs, Other.ExpirationSimTimeMs, 0.5));

	return SessionId != Other.SessionId
		|| Role != Other.Role
		|| GroundModeName != Other.GroundModeName
		|| AirModeName != Other.AirModeName
		|| WallModeName != Other.WallModeName
		|| ExitModeName != Other.ExitModeName
		|| WallState != Other.WallState
		|| Phase != Other.Phase
		|| bLeaderStationary != Other.bLeaderStationary
		|| (WallState != EPairedWallState::None && !WallNormal.Equals(Other.WallNormal, 0.05))
		|| WallLoseContactFrames != Other.WallLoseContactFrames
		|| WallReenterCooldownFrames != Other.WallReenterCooldownFrames
		|| bTimelineMismatch
		|| !TravelDirection.Equals(Other.TravelDirection, 1e-2)
		|| !FMath::IsNearlyEqual(CurrentSpeed, Other.CurrentSpeed, 5.0f)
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
	Out.Appendf("SessionId: %llu | Role: %u | Ground: %s | Air: %s | Wall: %s | WallState: %u | Phase: %u | Speed: %.1f | Dir: (%.2f, %.2f, %.2f)\n",
		SessionId,
		static_cast<uint32>(Role),
		TCHAR_TO_ANSI(*GroundModeName.ToString()),
		TCHAR_TO_ANSI(*AirModeName.ToString()),
		TCHAR_TO_ANSI(*WallModeName.ToString()),
		static_cast<uint32>(WallState),
		static_cast<uint32>(Phase),
		CurrentSpeed,
		TravelDirection.X,
		TravelDirection.Y,
		TravelDirection.Z);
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

	bool bShouldEndSession = bEndSession;
	if (bEnterWallFinish)
	{
		FPairedMovementSyncState* Existing = OutputState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
		if (!Existing || Existing->SessionId == 0 || (SessionId != 0 && Existing->SessionId != SessionId))
		{
			return false;
		}
		if (Existing->IsInWallFinish())
		{
			return false;
		}

		const float EffectiveFinishDuration = (WallFinishDurationSeconds > UE_SMALL_NUMBER)
			? WallFinishDurationSeconds
			: Existing->Params.WallParams.WallFinishDurationSeconds;
		if (Existing->Params.WallParams.bEnableWallFinish
			&& Existing->IsOnWall()
			&& Existing->TryPromoteToWallFinish(
				ApplyEffectParams.TimeStep->ServerFrame,
				ApplyEffectParams.TimeStep->BaseSimTimeMs,
				ApplyEffectParams.TimeStep->StepMs,
				EffectiveFinishDuration))
		{
			if (FMoverDefaultSyncState* DefaultSync = OutputState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
			{
				DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
				DefaultSync->SetTransforms_WorldSpace(
					DefaultSync->GetLocation_WorldSpace(),
					DefaultSync->GetOrientation_WorldSpace(),
					FVector::ZeroVector,
					FVector::ZeroVector,
					/*MovementBase=*/nullptr,
					NAME_None);
			}

			UE_LOGF(LogPairedMovementTypes, Log,
				"FPairedMovementControlEffect WALL_FINISH applied. Frame=%d Resim=%d SessionId=%llu Role=%u WallState=%u ExpFrame=%d FrozenSpeed=%.1f",
				ApplyEffectParams.TimeStep->ServerFrame,
				ApplyEffectParams.TimeStep->bIsResimulating ? 1 : 0,
				Existing->SessionId,
				static_cast<uint32>(Existing->Role),
				static_cast<uint32>(Existing->WallState),
				Existing->ExpirationServerFrame,
				Existing->CurrentSpeed);
			return true;
		}

		// 到达同步物理帧时已不在墙面或未启用终结演出：直接退化为常规结束与甩飞。
		bShouldEndSession = true;
	}

	if (bShouldEndSession)
	{
		if (FPairedMovementSyncState* Existing = OutputState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>())
		{
			if (Existing->SessionId != 0 && (SessionId == 0 || Existing->SessionId == SessionId))
			{
				const uint64 EndedSessionId = Existing->SessionId;
				const EPairedMovementRole EndedRole = Existing->Role;
				const EPairedWallState EndedWallState = bUseExitLaunchOverride ? ExitWallState : Existing->WallState;
				const FVector EndedWallNormal = bUseExitLaunchOverride ? ExitWallNormal : Existing->WallNormal;
				const FVector EndedTravelDir = bUseExitLaunchOverride ? InitialDirection : Existing->TravelDirection;
				const float EndedSpeed = bUseExitLaunchOverride ? ExitLaunchSpeed : Existing->CurrentSpeed;
				const FPairedFollowerLaunchParams LaunchParams = Existing->Params.FollowerLaunchParams;
				const bool bLaunchFollower = (EndedRole == EPairedMovementRole::Follower) && LaunchParams.bEnableFollowerExitLaunch;
				const bool bLaunchLeader = (EndedRole == EPairedMovementRole::Leader)
					&& LaunchParams.bEnableFollowerExitLaunch
					&& (LaunchParams.LeaderExitVelocityScale > UE_SMALL_NUMBER);

				Existing->Clear();
				Existing->LastEndedSessionId = EndedSessionId;
				Existing->bLastExitLaunched = bLaunchFollower;
				// 保留持久同步状态槽位仅清空字段（严禁 RemoveDataByType），确保 FMoverStateMachine::UpdateWorkingStateFromSyncState
				// 同帧将失效态覆盖回 WorkingSubstepStartData，使 ExitCheck 在同一物理帧立即切出配对模式。

				FVector PriorVel = FVector::ZeroVector;
				FVector ExitVel = FVector::ZeroVector;
				if (FMoverDefaultSyncState* DefaultSync = OutputState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
				{
					PriorVel = DefaultSync->GetVelocity_WorldSpace();
					if (bLaunchFollower)
					{
						// 跟随方（B）继承离开前最后速度并叠加额外速度/抬升/离墙外推，脱离基底进入 Falling 飞出。
						ExitVel = PairedMovementMath::ComputeFollowerExitLaunchVelocity(
							PriorVel,
							EndedTravelDir,
							EndedSpeed,
							EndedWallState,
							EndedWallNormal,
							LaunchParams);
						DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
						DefaultSync->SetTransforms_WorldSpace(
							DefaultSync->GetLocation_WorldSpace(),
							DefaultSync->GetOrientation_WorldSpace(),
							ExitVel,
							FVector::ZeroVector,
							/*MovementBase=*/nullptr,
							NAME_None);
					}
					else if (bLaunchLeader)
					{
						// 主导方（A）按 LeaderExitVelocityScale（默认 0.1）缩放继承飞出速度；仅当向上速度足够起跳时强制切 Falling，
						// 避免默认 0.1 小倍率在平地上触发 3 帧 Falling 动画闪烁。
						ExitVel = PairedMovementMath::ComputeLeaderExitLaunchVelocity(
							PriorVel,
							EndedTravelDir,
							EndedSpeed,
							EndedWallState,
							EndedWallNormal,
							LaunchParams);
						const bool bLeaderAirborneLaunch = (ExitVel.Z >= 120.0);
						Existing->bLastExitLaunched = bLeaderAirborneLaunch;
						DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
						DefaultSync->SetTransforms_WorldSpace(
							DefaultSync->GetLocation_WorldSpace(),
							DefaultSync->GetOrientation_WorldSpace(),
							ExitVel,
							FVector::ZeroVector,
							bLeaderAirborneLaunch ? nullptr : DefaultSync->GetMovementBase(),
							bLeaderAirborneLaunch ? NAME_None : DefaultSync->GetMovementBaseBoneName());
					}
					else
					{
						// 禁用飞出或缩放为 0 时，清除协同推进残留水平速度与意图。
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
				}

				UE_LOGF(LogPairedMovementTypes, Log,
					"FPairedMovementControlEffect END applied. Frame=%d Resim=%d SessionId=%llu Role=%u Launched=%d WallState=%u PriorVel=(%.1f,%.1f,%.1f) ExitVel=(%.1f,%.1f,%.1f)",
					ApplyEffectParams.TimeStep->ServerFrame,
					ApplyEffectParams.TimeStep->bIsResimulating ? 1 : 0,
					EndedSessionId,
					static_cast<uint32>(EndedRole),
					(bLaunchFollower || bLaunchLeader) ? 1 : 0,
					static_cast<uint32>(EndedWallState),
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
	State.bLastExitLaunched = false;
	State.bLeaderStationary = bLeaderStationary;
	State.Role = Role;
	State.GroundModeName = GroundModeName;
	State.AirModeName = AirModeName;
	State.WallModeName = WallModeName;
	State.ExitModeName = ExitModeName;
	State.WallState = EPairedWallState::None;
	State.Phase = EPairedMovementPhase::Active;
	State.WallFinishStartServerFrame = INDEX_NONE;
	State.WallNormal = FVector::ZeroVector;
	State.WallLoseContactFrames = 0;
	State.WallReenterCooldownFrames = 0;
	State.StartServerFrame = NowServerFrame;
	State.ExpirationServerFrame = (NowServerFrame != INDEX_NONE) ? (NowServerFrame + DurationFrames) : INDEX_NONE;
	State.StartSimTimeMs = NowSimTimeMs;
	State.ExpirationSimTimeMs = NowSimTimeMs + DurationSeconds * 1000.0;

	float InitialSpeed = 0.0f;
	if (!bLeaderStationary)
	{
		float UnusedMaxSpeed = 0.0f;
		float UnusedAcceleration = 0.0f;
		PairedMovementMath::ResolveSpeedProfile(EPairedWallState::None, Params, InitialSpeed, UnusedMaxSpeed, UnusedAcceleration);
	}
	else if (FMoverDefaultSyncState* DefaultSync = OutputState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
	{
		DefaultSync->MoveDirectionIntent = FVector::ZeroVector;
		DefaultSync->SetTransforms_WorldSpace(
			DefaultSync->GetLocation_WorldSpace(),
			DefaultSync->GetOrientation_WorldSpace(),
			FVector::ZeroVector,
			FVector::ZeroVector,
			/*MovementBase=*/nullptr,
			NAME_None);
	}

	State.TravelDirection = SafeHorizDir;
	State.CurrentSpeed = InitialSpeed;
	State.FallbackAnchorLocation = InitialAnchorLocation;
	State.FallbackAnchorVelocity = bLeaderStationary ? FVector::ZeroVector : InitialAnchorVelocity;
	State.FallbackFacingYaw = InitialFacingYaw;
	State.Params = Params;

	UE_LOGF(LogPairedMovementTypes, Log,
		"FPairedMovementControlEffect START applied. Frame=%d Resim=%d SessionId=%llu Role=%u Stationary=%d StartFrame=%d ExpFrame=%d LocalSimMs=%.1f",
		NowServerFrame,
		ApplyEffectParams.TimeStep->bIsResimulating ? 1 : 0,
		SessionId,
		static_cast<uint32>(Role),
		bLeaderStationary ? 1 : 0,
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
	Ar.SerializeBits(&bLeaderStationary, 1);
	Ar.SerializeBits(&bEnterWallFinish, 1);
	Ar.SerializeBits(&bUseExitLaunchOverride, 1);
	Ar << WallFinishDurationSeconds;
	uint8 ExitWallStateValue = static_cast<uint8>(ExitWallState);
	Ar << ExitWallStateValue << ExitWallNormal << ExitLaunchSpeed;
	if (Ar.IsLoading())
	{
		ExitWallState = ExitWallStateValue <= static_cast<uint8>(EPairedWallState::RightWall)
			? static_cast<EPairedWallState>(ExitWallStateValue)
			: EPairedWallState::None;
	}
	Ar << GroundModeName << AirModeName << WallModeName << ExitModeName;
	Ar << InitialDirection << InitialAnchorLocation << InitialAnchorVelocity << InitialFacingYaw;
	Params.NetSerialize(Ar);
}

UScriptStruct* FPairedMovementControlEffect::GetScriptStruct() const
{
	return StaticStruct();
}

FString FPairedMovementControlEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("PairedMovementControl Session=%llu Role=%u End=%d WallFinish=%d"),
		SessionId, static_cast<uint32>(Role), bEndSession ? 1 : 0, bEnterWallFinish ? 1 : 0);
}

bool FPairedMovementWallStateEffect::ApplyMovementEffect(FApplyMovementEffectParams& ApplyEffectParams, FMoverSyncState& OutputState)
{
	FApplyMovementEffectParams_Async AsyncParams{};
	AsyncParams.TimeStep = ApplyEffectParams.TimeStep;
	return ApplyMovementEffect_Async(AsyncParams, OutputState);
}

bool FPairedMovementWallStateEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	if (!ApplyEffectParams.TimeStep || SessionId == 0)
	{
		return false;
	}

	FPairedMovementSyncState* Existing = OutputState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	if (!Existing || Existing->SessionId != SessionId || !Existing->IsActive(*ApplyEffectParams.TimeStep))
	{
		return false;
	}

	const EPairedWallState PrevWallState = Existing->WallState;
	const bool bChangedSurfaceDomain = (PrevWallState == EPairedWallState::None) != (NewWallState == EPairedWallState::None);
	Existing->WallState = NewWallState;
	Existing->WallLoseContactFrames = 0;
	Existing->WallReenterCooldownFrames = FMath::Max(0, WallReenterCooldownFrames);

	if (NewWallState == EPairedWallState::None)
	{
		Existing->WallNormal = FVector::ZeroVector;
		FVector SafeHorizDir = TravelDirection.GetSafeNormal2D();
		if (SafeHorizDir.IsNearlyZero())
		{
			SafeHorizDir = Existing->TravelDirection.GetSafeNormal2D();
		}
		if (SafeHorizDir.IsNearlyZero())
		{
			SafeHorizDir = FVector::ForwardVector;
		}
		Existing->TravelDirection = SafeHorizDir;
	}
	else
	{
		const FVector UnitNormal = WallNormal.GetSafeNormal();
		if (UnitNormal.IsNearlyZero())
		{
			return false;
		}
		Existing->WallNormal = UnitNormal;
		FVector SafeDir = TravelDirection.GetSafeNormal();
		if (SafeDir.IsNearlyZero())
		{
			SafeDir = Existing->TravelDirection.GetSafeNormal();
		}
		if (!SafeDir.IsNearlyZero())
		{
			Existing->TravelDirection = SafeDir;
		}
	}

	if (bChangedSurfaceDomain)
	{
		// 平地 <-> 墙面切换时，严格重置为目标表面的下限速度，随后按目标表面的加速度重新递增。
		float TargetMinSpeed = 0.0f;
		float UnusedMaxSpeed = 0.0f;
		float UnusedAcceleration = 0.0f;
		PairedMovementMath::ResolveSpeedProfile(NewWallState, Existing->Params, TargetMinSpeed, UnusedMaxSpeed, UnusedAcceleration);
		Existing->CurrentSpeed = TargetMinSpeed;
	}

	UE_LOGF(LogPairedMovementTypes, Log,
		"FPairedMovementWallStateEffect applied. Frame=%d Resim=%d SessionId=%llu WallState=%u->%u Speed=%.1f Normal=(%.2f,%.2f,%.2f) Dir=(%.2f,%.2f,%.2f) Cooldown=%d",
		ApplyEffectParams.TimeStep->ServerFrame,
		ApplyEffectParams.TimeStep->bIsResimulating ? 1 : 0,
		SessionId,
		static_cast<uint32>(PrevWallState),
		static_cast<uint32>(Existing->WallState),
		Existing->CurrentSpeed,
		Existing->WallNormal.X, Existing->WallNormal.Y, Existing->WallNormal.Z,
		Existing->TravelDirection.X, Existing->TravelDirection.Y, Existing->TravelDirection.Z,
		Existing->WallReenterCooldownFrames);
	return true;
}

FInstantMovementEffect* FPairedMovementWallStateEffect::Clone() const
{
	return new FPairedMovementWallStateEffect(*this);
}

void FPairedMovementWallStateEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	uint8 WallStateValue = static_cast<uint8>(NewWallState);
	Ar << SessionId << WallStateValue << WallNormal << TravelDirection << WallReenterCooldownFrames;
	if (Ar.IsLoading())
	{
		NewWallState = WallStateValue <= static_cast<uint8>(EPairedWallState::RightWall)
			? static_cast<EPairedWallState>(WallStateValue)
			: EPairedWallState::None;
	}
}

UScriptStruct* FPairedMovementWallStateEffect::GetScriptStruct() const
{
	return StaticStruct();
}

FString FPairedMovementWallStateEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("PairedMovementWallState Session=%llu State=%u"),
		SessionId, static_cast<uint32>(NewWallState));
}

bool FPairedMovementActivationTargetData::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << TargetServerFrame;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

namespace PairedMovementMath
{
	void ResolveSpeedProfile(
		const EPairedWallState WallState,
		const FPairedMovementMotionParams& Params,
		float& OutMinSpeed,
		float& OutMaxSpeed,
		float& OutAcceleration)
	{
		if (WallState != EPairedWallState::None)
		{
			OutMinSpeed = FMath::Max(50.0f, Params.WallParams.WallMinSpeed);
			OutMaxSpeed = FMath::Max(OutMinSpeed, Params.WallParams.WallMaxSpeed);
			OutAcceleration = FMath::Max(0.0f, Params.WallParams.WallAcceleration);
			return;
		}

		OutMinSpeed = FMath::Max(50.0f, Params.GroundMinSpeed);
		OutMaxSpeed = FMath::Max(OutMinSpeed, Params.GroundMaxSpeed);
		OutAcceleration = FMath::Max(0.0f, Params.GroundAcceleration);
	}

	float AdvanceSpeed(
		const float CurrentSpeed,
		const float MinSpeed,
		const float MaxSpeed,
		const float Acceleration,
		const float DeltaSeconds)
	{
		const float SafeMin = FMath::Max(50.0f, MinSpeed);
		const float SafeMax = FMath::Max(SafeMin, MaxSpeed);
		const float BaseSpeed = (CurrentSpeed > UE_SMALL_NUMBER)
			? FMath::Clamp(CurrentSpeed, SafeMin, SafeMax)
			: SafeMin;

		if (DeltaSeconds <= UE_SMALL_NUMBER || Acceleration <= UE_SMALL_NUMBER)
		{
			return BaseSpeed;
		}

		return FMath::Clamp(BaseSpeed + Acceleration * DeltaSeconds, SafeMin, SafeMax);
	}

	float ResolveMaxPossibleSpeed(const FPairedMovementMotionParams& Params)
	{
		const float GroundPeak = FMath::Max(50.0f, FMath::Max(Params.GroundMinSpeed, Params.GroundMaxSpeed));
		const float WallPeak = FMath::Max(50.0f, FMath::Max(Params.WallParams.WallMinSpeed, Params.WallParams.WallMaxSpeed));
		return FMath::Max(GroundPeak, WallPeak);
	}

	void ComputeControlledHorizontalStep(
		const FVector& CurrentDirection,
		const float CurrentSpeed,
		const FVector& MoveInputWorld,
		const FPairedMovementMotionParams& Params,
		const float DeltaSeconds,
		FVector& OutNextDirection,
		FVector& OutHorizontalVelocity,
		float& OutNextSpeed)
	{
		FVector SafeDir = CurrentDirection.GetSafeNormal2D();
		if (SafeDir.IsNearlyZero())
		{
			SafeDir = FVector::ForwardVector;
		}

		float MinSpeed = 0.0f;
		float MaxSpeed = 0.0f;
		float Acceleration = 0.0f;
		ResolveSpeedProfile(EPairedWallState::None, Params, MinSpeed, MaxSpeed, Acceleration);
		const float NextSpeed = AdvanceSpeed(CurrentSpeed, MinSpeed, MaxSpeed, Acceleration, DeltaSeconds);
		const double ForwardSpeed = static_cast<double>(NextSpeed);
		OutNextSpeed = NextSpeed;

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

		// 类 Falling 空中控制模型：在当前递增推进速度基础上叠加受 PlayerControlRatio 缩放的水平加速度。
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
			const double MinSlowSpeed = ForwardSpeed * static_cast<double>(FMath::Clamp(Params.MinForwardSpeedRatio, 0.1f, 1.0f));
			TargetSpeed = FMath::Clamp(CombinedVelocity.Size2D(), MinSlowSpeed, ForwardSpeed);
		}

		OutNextDirection = NextDir;
		OutHorizontalVelocity = NextDir * TargetSpeed;
		OutHorizontalVelocity.Z = 0.0;
	}

	bool IsWallSurfaceNormal(const FVector& SurfaceNormal, const float MaxWallNormalZ)
	{
		const FVector UnitNormal = SurfaceNormal.GetSafeNormal();
		if (UnitNormal.IsNearlyZero())
		{
			return false;
		}
		return FMath::Abs(UnitNormal.Z) <= static_cast<double>(FMath::Clamp(MaxWallNormalZ, 0.05f, 0.95f)) + 1e-4;
	}

	bool ResolveWallImpact(
		const FVector& TravelDirection,
		const FVector& WallNormal,
		const FVector& MoveInputWorld,
		const FVector& ControlForwardWorld,
		const FPairedWallDragParams& WallParams,
		EPairedWallState& OutWallState,
		FVector& OutInitialWallDirection)
	{
		OutWallState = EPairedWallState::None;
		OutInitialWallDirection = FVector::ForwardVector;

		const FVector UnitNormal = WallNormal.GetSafeNormal();
		if (!IsWallSurfaceNormal(UnitNormal, WallParams.WallMaxNormalZ))
		{
			return false;
		}

		const FVector NormalHoriz = UnitNormal.GetSafeNormal2D();
		const FVector TravelHoriz = TravelDirection.GetSafeNormal2D();
		if (NormalHoriz.IsNearlyZero() || TravelHoriz.IsNearlyZero())
		{
			return false;
		}

		// 必须朝墙面内侧推进才触发吸附，背离或纯平行掠过墙面不误吸附。
		if (FVector::DotProduct(TravelHoriz, NormalHoriz) > static_cast<double>(WallParams.WallMaxApproachDot))
		{
			return false;
		}

		// UE 左手坐标系：沿 LeftWallTangent = Normal x Up 前进时，角色右侧为 Up x LeftWallTangent = +Normal，墙体位于左侧（LeftWall）。
		const FVector LeftWallTangent = FVector::CrossProduct(NormalHoriz, FVector::UpVector).GetSafeNormal();
		if (LeftWallTangent.IsNearlyZero())
		{
			return false;
		}

		constexpr double HeadOnDotThreshold = 0.15;
		const double TravelAlongLeft = FVector::DotProduct(TravelHoriz, LeftWallTangent);
		if (FMath::Abs(TravelAlongLeft) >= HeadOnDotThreshold)
		{
			OutWallState = (TravelAlongLeft >= 0.0) ? EPairedWallState::LeftWall : EPairedWallState::RightWall;
		}
		else
		{
			const FVector InputHoriz = MoveInputWorld.GetSafeNormal2D();
			const double InputAlongLeft = !InputHoriz.IsNearlyZero() ? FVector::DotProduct(InputHoriz, LeftWallTangent) : 0.0;
			if (FMath::Abs(InputAlongLeft) >= 0.1)
			{
				OutWallState = (InputAlongLeft >= 0.0) ? EPairedWallState::LeftWall : EPairedWallState::RightWall;
			}
			else
			{
				const FVector ControlHoriz = ControlForwardWorld.GetSafeNormal2D();
				const double ControlAlongLeft = !ControlHoriz.IsNearlyZero() ? FVector::DotProduct(ControlHoriz, LeftWallTangent) : 0.0;
				if (FMath::Abs(ControlAlongLeft) >= 0.1)
				{
					OutWallState = (ControlAlongLeft >= 0.0) ? EPairedWallState::LeftWall : EPairedWallState::RightWall;
				}
				else
				{
					OutWallState = EPairedWallState::LeftWall;
				}
			}
		}

		const FVector BaseHorizTangent = (OutWallState == EPairedWallState::LeftWall) ? LeftWallTangent : -LeftWallTangent;
		FVector ProjectedTangent = FVector::VectorPlaneProject(BaseHorizTangent, UnitNormal).GetSafeNormal();
		if (ProjectedTangent.IsNearlyZero())
		{
			ProjectedTangent = BaseHorizTangent;
		}

		OutInitialWallDirection = ProjectedTangent;
		return true;
	}

	void ComputeWallControlledStep(
		const FVector& CurrentDirection,
		const float CurrentSpeed,
		const FVector& WallNormal,
		const EPairedWallState WallState,
		const FVector& MoveInputWorld,
		const FVector& ControlRightWorld,
		const FPairedMovementMotionParams& Params,
		const float DeltaSeconds,
		FVector& OutNextDirection,
		FVector& OutWallVelocity,
		float& OutNextSpeed)
	{
		const FVector UnitNormal = WallNormal.GetSafeNormal();
		const FVector NormalHoriz = UnitNormal.GetSafeNormal2D();
		if (UnitNormal.IsNearlyZero() || NormalHoriz.IsNearlyZero() || WallState == EPairedWallState::None)
		{
			ComputeControlledHorizontalStep(CurrentDirection, CurrentSpeed, MoveInputWorld, Params, DeltaSeconds, OutNextDirection, OutWallVelocity, OutNextSpeed);
			return;
		}

		const FVector LeftWallHoriz = FVector::CrossProduct(NormalHoriz, FVector::UpVector).GetSafeNormal();
		const FVector BaseHoriz = (WallState == EPairedWallState::LeftWall) ? LeftWallHoriz : -LeftWallHoriz;
		FVector WallForward = FVector::VectorPlaneProject(BaseHoriz, UnitNormal).GetSafeNormal();
		if (WallForward.IsNearlyZero())
		{
			WallForward = BaseHoriz;
		}

		FVector WallUp = FVector::VectorPlaneProject(FVector::UpVector, UnitNormal).GetSafeNormal();
		WallUp = (WallUp - FVector::DotProduct(WallUp, WallForward) * WallForward).GetSafeNormal();
		if (WallUp.IsNearlyZero())
		{
			WallUp = FVector::UpVector;
		}

		// 将当前 3D 航向重投影到最新墙面正交切基 (WallForward, WallUp)，自动贴合弧面与平缓折角墙且禁止掉头。
		float WallMinSpeed = 0.0f;
		float WallMaxSpeed = 0.0f;
		float WallAcceleration = 0.0f;
		ResolveSpeedProfile(WallState, Params, WallMinSpeed, WallMaxSpeed, WallAcceleration);
		const float NextSpeed = AdvanceSpeed(CurrentSpeed, WallMinSpeed, WallMaxSpeed, WallAcceleration, DeltaSeconds);
		const double SafeSpeed = static_cast<double>(NextSpeed);
		OutNextSpeed = NextSpeed;
		const double MaxSinPitch = FMath::Sin(FMath::DegreesToRadians(static_cast<double>(FMath::Clamp(Params.WallParams.MaxWallPitchDegrees, 0.0f, 75.0f))));

		double ProjFwd = FVector::DotProduct(CurrentDirection, WallForward);
		double ProjUp = FVector::DotProduct(CurrentDirection, WallUp);
		FVector ProjectedDir = WallForward;
		if (ProjFwd > 0.1)
		{
			ProjectedDir = (WallForward * ProjFwd + WallUp * ProjUp).GetSafeNormal();
			const double ClampedUp = FMath::Clamp(FVector::DotProduct(ProjectedDir, WallUp), -MaxSinPitch, MaxSinPitch);
			const double ClampedFwd = FMath::Sqrt(FMath::Max(0.0, 1.0 - ClampedUp * ClampedUp));
			ProjectedDir = (WallForward * ClampedFwd + WallUp * ClampedUp).GetSafeNormal();
		}

		if (DeltaSeconds <= UE_SMALL_NUMBER)
		{
			OutNextDirection = ProjectedDir;
			OutWallVelocity = ProjectedDir * SafeSpeed;
			return;
		}

		const FVector HorizInput = FVector(MoveInputWorld.X, MoveInputWorld.Y, 0.0).GetClampedToMaxSize(1.0);
		const double ControlRatio = static_cast<double>(FMath::Clamp(Params.WallParams.WallControlRatio, 0.0f, 1.0f));
		const double EffectiveAccel = static_cast<double>(FMath::Max(0.0f, Params.WallParams.WallControlAcceleration)) * ControlRatio;

		if (HorizInput.IsNearlyZero() || EffectiveAccel <= UE_SMALL_NUMBER)
		{
			OutNextDirection = ProjectedDir;
			OutWallVelocity = ProjectedDir * SafeSpeed;
			return;
		}

		// 提取玩家平地左右控制轴（A = -1, D = +1）：
		// 旋转 90° 贴至墙面后，左墙（墙在左）A 向墙偏上 / D 离墙偏下；右墙（墙在右）D 向墙偏上 / A 离墙偏下。
		FVector RefRight = ControlRightWorld.GetSafeNormal2D();
		if (RefRight.IsNearlyZero())
		{
			RefRight = FVector::CrossProduct(FVector::UpVector, WallForward.GetSafeNormal2D()).GetSafeNormal();
		}
		const double RawLeftRight = !RefRight.IsNearlyZero()
			? FMath::Clamp(FVector::DotProduct(HorizInput, RefRight), -1.0, 1.0)
			: 0.0;
		double WallUpInput = (WallState == EPairedWallState::LeftWall) ? -RawLeftRight : RawLeftRight;
		if (Params.WallParams.bInvertWallVerticalSteer)
		{
			WallUpInput = -WallUpInput;
		}

		if (FMath::IsNearlyZero(WallUpInput, 1e-4))
		{
			OutNextDirection = ProjectedDir;
			OutWallVelocity = ProjectedDir * SafeSpeed;
			return;
		}

		const FVector BaseVelocity = ProjectedDir * SafeSpeed;
		const FVector CombinedVelocity = BaseVelocity + WallUp * (WallUpInput * EffectiveAccel * static_cast<double>(DeltaSeconds));
		FVector RawNextDir = CombinedVelocity.GetSafeNormal();
		if (RawNextDir.IsNearlyZero() || FVector::DotProduct(RawNextDir, WallForward) <= 0.0)
		{
			RawNextDir = ProjectedDir;
		}

		const double NextUp = FMath::Clamp(FVector::DotProduct(RawNextDir, WallUp), -MaxSinPitch, MaxSinPitch);
		const double NextFwd = FMath::Sqrt(FMath::Max(0.0, 1.0 - NextUp * NextUp));
		OutNextDirection = (WallForward * NextFwd + WallUp * NextUp).GetSafeNormal();
		OutWallVelocity = OutNextDirection * SafeSpeed;
	}

	float ComputeLeaderWallStandOffDistance(const float CapsuleRadius, const EPairedWallState WallState, const FPairedWallDragParams& WallParams)
	{
		const float SafeRadius = FMath::Max(18.0f, CapsuleRadius);
		const float SafeClearance = FMath::Max(0.0f, WallParams.WallStandOffClearanceCm);
		float LateralSeparation = 0.0f;
		if (WallState == EPairedWallState::LeftWall)
		{
			LateralSeparation = static_cast<float>(FMath::Abs(WallParams.LeftWallFollowerOffset.Y));
		}
		else if (WallState == EPairedWallState::RightWall)
		{
			LateralSeparation = static_cast<float>(FMath::Abs(WallParams.RightWallFollowerOffset.Y));
		}
		return SafeRadius + SafeClearance + LateralSeparation;
	}

	float GetCameraWallSideSign(const EPairedWallState WallState)
	{
		if (WallState == EPairedWallState::LeftWall)
		{
			return -1.0f;
		}
		if (WallState == EPairedWallState::RightWall)
		{
			return 1.0f;
		}
		return 0.0f;
	}

	void ResolveFollowerRelativePose(
		const EPairedWallState WallState,
		const FPairedMovementMotionParams& Params,
		FVector& OutRelativeOffset,
		float& OutRelativeYawDegrees)
	{
		if (WallState == EPairedWallState::LeftWall)
		{
			OutRelativeOffset = Params.WallParams.LeftWallFollowerOffset;
			OutRelativeYawDegrees = Params.WallParams.LeftWallFollowerYawDegrees;
			return;
		}
		if (WallState == EPairedWallState::RightWall)
		{
			OutRelativeOffset = Params.WallParams.RightWallFollowerOffset;
			OutRelativeYawDegrees = Params.WallParams.RightWallFollowerYawDegrees;
			return;
		}

		OutRelativeOffset = Params.FollowerRelativeOffset;
		OutRelativeYawDegrees = Params.FollowerRelativeYawDegrees;
	}

	void ComputeFollowerAnchor(
		const FVector& LeaderLocation,
		const FVector& LeaderVelocity,
		const FVector& LeaderDirection,
		const bool bLeaderAlreadyTickedThisFrame,
		const EPairedWallState LeaderWallState,
		const FPairedMovementMotionParams& Params,
		const float DeltaSeconds,
		FVector& OutLeaderEndLocation,
		FVector& OutAnchorLocation,
		float& OutTargetFacingYaw,
		const bool bLeaderStationary)
	{
		FVector SafeDirHoriz = LeaderDirection.GetSafeNormal2D();
		if (SafeDirHoriz.IsNearlyZero())
		{
			SafeDirHoriz = LeaderVelocity.GetSafeNormal2D();
		}
		if (SafeDirHoriz.IsNearlyZero())
		{
			SafeDirHoriz = FVector::ForwardVector;
		}

		const FVector FallbackDir3D = !LeaderDirection.GetSafeNormal().IsNearlyZero() ? LeaderDirection.GetSafeNormal() : SafeDirHoriz;
		float FallbackMinSpeed = 0.0f;
		float UnusedMaxSpeed = 0.0f;
		float UnusedAccel = 0.0f;
		ResolveSpeedProfile(LeaderWallState, Params, FallbackMinSpeed, UnusedMaxSpeed, UnusedAccel);
		const double FallbackSpeed = static_cast<double>(FallbackMinSpeed);
		const FVector EffectiveVelocity = (LeaderVelocity.SizeSquared() > 100.0)
			? LeaderVelocity
			: (FallbackDir3D * FallbackSpeed);

		OutLeaderEndLocation = (bLeaderAlreadyTickedThisFrame || bLeaderStationary)
			? LeaderLocation
			: (LeaderLocation + EffectiveVelocity * static_cast<double>(FMath::Max(DeltaSeconds, 0.0f)));

		FVector RelativeOffset = FVector::ZeroVector;
		float RelativeYawDegrees = 0.0f;
		ResolveFollowerRelativePose(LeaderWallState, Params, RelativeOffset, RelativeYawDegrees);

		// UE 左手坐标系：Right = Up x Forward；贴墙时沿 3D 俯仰切向构造刚性基底，与双人网格体视觉倾角精确对齐。
		const FVector RightDir = FVector::CrossProduct(FVector::UpVector, SafeDirHoriz).GetSafeNormal();
		FVector AnchorForward = SafeDirHoriz;
		FVector AnchorUp = FVector::UpVector;
		if (LeaderWallState != EPairedWallState::None)
		{
			const FVector Dir3D = LeaderDirection.GetSafeNormal();
			if (!Dir3D.IsNearlyZero())
			{
				AnchorForward = Dir3D;
				const FVector TiltedUp = FVector::CrossProduct(AnchorForward, RightDir).GetSafeNormal();
				if (!TiltedUp.IsNearlyZero())
				{
					AnchorUp = TiltedUp;
				}
			}
		}

		OutAnchorLocation = OutLeaderEndLocation
			+ AnchorForward * RelativeOffset.X
			+ RightDir * RelativeOffset.Y
			+ AnchorUp * RelativeOffset.Z;

		OutTargetFacingYaw = static_cast<float>(FRotator::NormalizeAxis(
			SafeDirHoriz.Rotation().Yaw + static_cast<double>(RelativeYawDegrees)));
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
		ComputeFollowerAnchor(
			LeaderLocation,
			LeaderVelocity,
			LeaderDirection,
			bLeaderAlreadyTickedThisFrame,
			EPairedWallState::None,
			Params,
			DeltaSeconds,
			OutLeaderEndLocation,
			OutAnchorLocation,
			OutTargetFacingYaw);
	}

	float ComputeYawRateDegrees(
		const float CurrentYaw,
		const float TargetYaw,
		const float MaxTurnRateDegPerSec,
		const float DeltaSeconds,
		const float DeadzoneDegrees,
		const float InterpSpeed)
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
		const float MaxNoOvershootRate = FMath::Abs(DeltaYaw) / DeltaSeconds;
		const float RateCap = FMath::Min(SafeMaxRate, MaxNoOvershootRate);
		const float DesiredRate = (InterpSpeed > UE_SMALL_NUMBER)
			? (DeltaYaw * InterpSpeed)
			: (DeltaYaw / DeltaSeconds);
		return FMath::Clamp(DesiredRate, -RateCap, RateCap);
	}

	FQuat ComputeVisualMeshTiltQuat(
		const FVector& LeaderMoveDirection,
		const EPairedWallState WallState,
		const FVector& WallNormal,
		const float ParticipantRelativeYawDegrees,
		const float MaxPitchDegrees)
	{
		const FVector Dir3D = LeaderMoveDirection.GetSafeNormal();
		if (Dir3D.IsNearlyZero())
		{
			return FQuat::Identity;
		}

		const double SafeMaxPitch = static_cast<double>(FMath::Clamp(MaxPitchDegrees, 0.0f, 75.0f));
		const double PitchDeg = (SafeMaxPitch > UE_SMALL_NUMBER)
			? FMath::Clamp(FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Dir3D.Z, -0.98, 0.98))), -SafeMaxPitch, SafeMaxPitch)
			: 0.0;

		double RollDeg = 0.0;
		if (WallState != EPairedWallState::None)
		{
			const FVector UnitNormal = WallNormal.GetSafeNormal();
			const FVector HorizFwd = Dir3D.GetSafeNormal2D();
			if (!UnitNormal.IsNearlyZero() && !HorizFwd.IsNearlyZero() && FMath::Abs(UnitNormal.Z) > 1e-3)
			{
				const FVector WallUp = FVector::VectorPlaneProject(FVector::UpVector, UnitNormal).GetSafeNormal();
				const FVector LeaderRight = FVector::CrossProduct(FVector::UpVector, HorizFwd).GetSafeNormal();
				if (!WallUp.IsNearlyZero() && !LeaderRight.IsNearlyZero())
				{
					const double UpDotRight = FVector::DotProduct(WallUp, LeaderRight);
					const double UpDotUp = FMath::Max(FVector::DotProduct(WallUp, FVector::UpVector), 1e-4);
					RollDeg = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(UpDotRight, UpDotUp)), -35.0, 35.0);
				}
			}
		}

		if (FMath::IsNearlyZero(PitchDeg, 1e-3) && FMath::IsNearlyZero(RollDeg, 1e-3))
		{
			return FQuat::Identity;
		}

		// 先按 Pitch 在垂直切面抬/俯，再绕水平前向施加倾斜墙面的 Roll，使倾斜前向精确贴合墙面切平面。
		const FQuat PitchQuat = FRotator(PitchDeg, 0.0, 0.0).Quaternion();
		const FQuat RollQuat = FRotator(0.0, 0.0, RollDeg).Quaternion();
		const FQuat LeaderTiltQuat = (RollQuat * PitchQuat).GetNormalized();

		if (FMath::IsNearlyZero(ParticipantRelativeYawDegrees, 1e-2f))
		{
			return LeaderTiltQuat;
		}

		// 通过共轭变换 R_rel^-1 * Tilt_L * R_rel 将主导方局部空间倾角无损映射到任意相对偏角（如平地 180° 对向）的跟随方局部空间。
		const FQuat RelYawQuat = FRotator(0.0, static_cast<double>(ParticipantRelativeYawDegrees), 0.0).Quaternion();
		return (RelYawQuat.Inverse() * LeaderTiltQuat * RelYawQuat).GetNormalized();
	}

	FVector ComputeFollowerExitLaunchVelocity(
		const FVector& PriorVelocity,
		const FVector& LastTravelDirection,
		const float LastSpeed,
		const EPairedWallState WallState,
		const FVector& WallNormal,
		const FPairedFollowerLaunchParams& LaunchParams)
	{
		FVector LaunchDir = LastTravelDirection.GetSafeNormal();
		if (LaunchDir.IsNearlyZero())
		{
			LaunchDir = PriorVelocity.GetSafeNormal();
		}
		if (LaunchDir.IsNearlyZero())
		{
			LaunchDir = FVector::ForwardVector;
		}

		const double InheritedSpeed = LaunchParams.bInheritPriorSpeed
			? ((LastSpeed > UE_SMALL_NUMBER) ? static_cast<double>(LastSpeed) : PriorVelocity.Size())
			: 0.0;
		const double ExtraSpeed = static_cast<double>(FMath::Max(0.0f, LaunchParams.ExtraLaunchSpeed));
		FVector LaunchVelocity = LaunchDir * (InheritedSpeed + ExtraSpeed);

		if (WallState != EPairedWallState::None)
		{
			const FVector UnitWallNormal = WallNormal.GetSafeNormal();
			const double OutwardBoost = static_cast<double>(FMath::Max(0.0f, LaunchParams.WallOutwardBoost));
			if (!UnitWallNormal.IsNearlyZero() && OutwardBoost > UE_SMALL_NUMBER)
			{
				LaunchVelocity += UnitWallNormal * OutwardBoost;
			}
		}

		const double UpwardBoost = static_cast<double>(FMath::Max(0.0f, LaunchParams.LaunchUpwardBoost));
		if (UpwardBoost > UE_SMALL_NUMBER)
		{
			LaunchVelocity.Z += UpwardBoost;
		}

		if (LaunchParams.MaxLaunchSpeed > UE_SMALL_NUMBER)
		{
			LaunchVelocity = LaunchVelocity.GetClampedToMaxSize(static_cast<double>(LaunchParams.MaxLaunchSpeed));
		}

		return LaunchVelocity;
	}

	FVector ComputeLeaderExitLaunchVelocity(
		const FVector& PriorVelocity,
		const FVector& LastTravelDirection,
		const float LastSpeed,
		const EPairedWallState WallState,
		const FVector& WallNormal,
		const FPairedFollowerLaunchParams& LaunchParams)
	{
		const float Scale = FMath::Max(0.0f, LaunchParams.LeaderExitVelocityScale);
		if (!LaunchParams.bEnableFollowerExitLaunch || Scale <= UE_SMALL_NUMBER)
		{
			return FVector::ZeroVector;
		}
		return ComputeFollowerExitLaunchVelocity(PriorVelocity, LastTravelDirection, LastSpeed, WallState, WallNormal, LaunchParams)
			* static_cast<double>(Scale);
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
