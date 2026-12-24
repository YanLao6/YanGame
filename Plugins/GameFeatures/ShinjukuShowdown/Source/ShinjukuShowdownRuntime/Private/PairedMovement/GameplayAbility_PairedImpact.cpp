#include "PairedMovement/GameplayAbility_PairedImpact.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbility_PairedImpact)

UGameplayAbility_PairedImpact::UGameplayAbility_PairedImpact(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	LeaderGroundModeName = UChaosPairedHoldMode::ModeName;
	LeaderAirModeName = UChaosPairedHoldMode::ModeName;
	FollowerModeName = UChaosPairedFollowMode::ModeName;
	ExitModeName = NAME_None;

	bLoopSceneAnimation = false;
	bHoldEndPoseUntilMoverExit = true;
	bEndOnInputRelease = false;
	bUseSceneAuthoredRelativeOffset = true;
	bUseSceneDuration = true;

	ActiveCameraShot.PriorityOverride = 110;
	ActiveCameraShot.bApplyToFollower = true;
	ActiveCameraShot.bUseWallSideAsScalar = false;

	SetAssetTags(FGameplayTagContainer(PairedMovementTags::Ability_ShinjukuShowdown_GojoRedClamp));
}

bool UGameplayAbility_PairedImpact::BuildSessionMotionParams(APawn& Leader, APawn& Follower, FPairedMovementMotionParams& OutParams) const
{
	OutParams = FPairedMovementMotionParams();
	OutParams.GroundMinSpeed = 50.0f;
	OutParams.GroundMaxSpeed = 50.0f;
	OutParams.GroundAcceleration = 0.0f;
	OutParams.PlayerControlRatio = 0.0f;
	OutParams.ControlAcceleration = 0.0f;
	OutParams.MaxTurnRateDegPerSec = LeaderTurnRateDegPerSec;
	OutParams.TurnInterpSpeed = LeaderTurnInterpSpeed;
	OutParams.MaxDurationSeconds = FMath::Max(0.1f, FallbackDurationSeconds);

	OutParams.FollowerRelativeOffset = FallbackFollowerRelativeOffset;
	OutParams.FollowerRelativeYawDegrees = FallbackFollowerRelativeYawDegrees;
	OutParams.FollowerMaxTrackingSpeed = FollowerMaxTrackingSpeed;
	OutParams.FollowerTurnRateDegPerSec = FollowerTurnRateDegPerSec;
	OutParams.FollowerTurnInterpSpeed = FollowerTurnInterpSpeed;

	OutParams.WallParams.bEnableWallDrag = false;
	OutParams.WallParams.bEnableWallFinish = false;

	OutParams.FollowerLaunchParams.bEnableFollowerExitLaunch = true;
	OutParams.FollowerLaunchParams.bInheritPriorSpeed = false;
	OutParams.FollowerLaunchParams.ExtraLaunchSpeed = KnockbackSpeed;
	OutParams.FollowerLaunchParams.LaunchUpwardBoost = KnockbackUpwardBoost;
	OutParams.FollowerLaunchParams.WallOutwardBoost = 0.0f;
	OutParams.FollowerLaunchParams.MaxLaunchSpeed = MaxKnockbackSpeed;
	OutParams.FollowerLaunchParams.LeaderExitVelocityScale = 0.0f;

	return true;
}
