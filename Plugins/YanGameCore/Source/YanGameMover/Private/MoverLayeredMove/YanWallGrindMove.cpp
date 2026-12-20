#include "MoverLayeredMove/YanWallGrindMove.h"

#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanWallGrindPath.h"
#include "MoverMode/Grappling/YanGrappleState.h"
#include "MoverSimulationTypes.h"
#include "MoverTypes.h"
#include "UObject/CoreNet.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanWallGrindMove)

UE_DEFINE_GAMEPLAY_TAG(Mover_IsWallGrinding, "Mover.IsWallGrinding");

namespace YanWallGrind
{
	// 限速比对的容差（cm/s）：位置差反推的速度与理论值本就有浮点级出入，不留容差会持续误判
	constexpr float SpeedErrorAllowance = 0.5f;
}

FYanLayeredMove_WallGrind::FYanLayeredMove_WallGrind()
{
	// 兜底上限而非预期时长：正常由推进走完、时长硬上限、发起方终止或被推方挣脱终结，
	// 本值只保证一方掉线时另一方不会被永久钉住
	DurationMs = 8000.f;

	// 必须接管朝向，故不能像瞬移那样只覆盖速度
	MixMode = EMoveMixMode::OverrideAll;
}

double FYanLayeredMove_WallGrind::ComputePathTotalLength() const
{
	return UsesSurfacePath()
		? YanWallGrindPath::ComputeTotalLength(SurfacePath)
		: YanWallGrindPath::ComputeTotalLength(Path);
}

double FYanLayeredMove_WallGrind::ComputeEffectiveDurationSeconds() const
{
	const double TotalLength = ComputePathTotalLength();
	const double NaturalDuration = YanWallGrindPath::ComputeDuration(EntrySpeed, Deceleration, TotalLength);
	if (MaxGrindDurationSeconds > 0.f)
	{
		return FMath::Min(NaturalDuration, static_cast<double>(MaxGrindDurationSeconds));
	}
	return NaturalDuration;
}

bool FYanLayeredMove_WallGrind::EvaluateSurfacePoseAtElapsed(
	const double GrindElapsedSeconds,
	FVector& OutPathLocation,
	FVector& OutTangent,
	FVector& OutSurfaceNormal,
	double& OutTraveledDistance) const
{
	const double TotalLength = ComputePathTotalLength();
	const double EffectiveDuration = ComputeEffectiveDurationSeconds();
	const double ClampedElapsed = FMath::Clamp(GrindElapsedSeconds, 0.0, EffectiveDuration);
	OutTraveledDistance = YanWallGrindPath::ComputeTraveledDistance(EntrySpeed, Deceleration, ClampedElapsed, TotalLength);

	if (UsesSurfacePath())
	{
		return YanWallGrindPath::EvaluateSurfaceAtDistance(SurfacePath, OutTraveledDistance, OutPathLocation, OutTangent, OutSurfaceNormal);
	}

	if (!YanWallGrindPath::EvaluateAtDistance(Path, OutTraveledDistance, OutPathLocation, OutTangent))
	{
		OutSurfaceNormal = FVector::UpVector;
		return false;
	}

	const FVector Outward = FVector::CrossProduct(OutTangent, FVector::UpVector).GetSafeNormal();
	OutSurfaceNormal = Outward.IsNearlyZero() ? FVector::UpVector : Outward;
	return true;
}

bool FYanLayeredMove_WallGrind::HasGameplayTag(FGameplayTag TagToFind, bool bExactMatch) const
{
	if (bSessionEnded)
	{
		return false;
	}
	if (bExactMatch)
	{
		return TagToFind.MatchesTagExact(Mover_IsWallGrinding) || TagToFind.MatchesTagExact(Mover_DisableLanding);
	}
	return TagToFind.MatchesTag(Mover_IsWallGrinding) || TagToFind.MatchesTag(Mover_DisableLanding);
}

void FYanLayeredMove_WallGrind::GetGameplayTags(FGameplayTagContainer& InOutTags) const
{
	if (!bSessionEnded)
	{
		InOutTags.AddTag(Mover_IsWallGrinding);
		InOutTags.AddTag(Mover_DisableLanding);
	}
}

bool FYanLayeredMove_WallGrind::GenerateMove(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, const UMoverComponent* MoverComp, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove)
{
	return GenerateMove_Async(StartState, TimeStep, SimBlackboard, OutProposedMove);
}

bool FYanLayeredMove_WallGrind::GenerateMove_Async(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove)
{
	const FMoverDefaultSyncState* SyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (bSessionEnded || !SyncState)
	{
		return false;
	}

	const float DeltaSeconds = TimeStep.StepMs / 1000.f;
	if (DeltaSeconds <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}

	// 折线退化则本效果无从求值，立即让位给常规移动模式
	if (!UsesSurfacePath() && Path.Num() < 2)
	{
		DurationMs = 0.f;
		return false;
	}

	if (SessionId == 0 && (bCanBreakFree || bEndOnGrindIntentCleared))
	{
		const FYanCharacterInputs* YanInputs = StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();

		const bool bBreakFreeUnlocked = TimeStep.BaseSimTimeMs >= BreakFreeUnlockSimTimeMs;
		const bool bBreakFreeRising   = YanInputs && YanInputs->bWantsToBreakFree
		                                && !FYanBreakFreePulseState::WasBreakFreePressedLastStep(StartState.SyncState);
		const bool bBrokeFree  = bCanBreakFree && bBreakFreeUnlocked && bBreakFreeRising;
		const bool bIntentGone = bEndOnGrindIntentCleared && (!YanInputs || !YanInputs->bWantsToWallGrind);

		if (bBrokeFree || bIntentGone)
		{
			// 时长小于已存活时长即视为结束，等价于 IsFinished 返回真。
			// 判定源自随输入包上传并参与重演的输入位，两端在同一模拟步得到相同结果
			DurationMs = 0.f;
			return false;
		}
	}

	const FVector CurrentLocation = SyncState->GetLocation_WorldSpace();

	const double NowMs = ServerStepMs > 0.0 ? TimeStep.ServerFrame * ServerStepMs : TimeStep.BaseSimTimeMs;
	const double StartMs = ServerStepMs > 0.0 ? ScheduledStartSimTimeMs : StartSimTimeMs;
	const double ElapsedSinceStartMs = NowMs - StartMs;
	if (ServerStepMs > 0.0 && TimeStep.ServerFrame < StartFrame)
	{
		return false;
	}

	const double GrindElapsedSeconds = (NowMs - GrindStartSimTimeMs) / 1000.0;
	FVector Tangent       = FVector::ZeroVector;
	FVector SurfaceNormal = FVector::UpVector;
	FVector Velocity      = FVector::ZeroVector;

	if (GrindElapsedSeconds < 0.0 && PullDurationMs > 0.f && ElapsedSinceStartMs < PullDurationMs)
	{
		const FVector PathStartLocation = ComputeTargetLocation(0.0, Tangent, SurfaceNormal);

		const float LinearFraction     = FMath::Clamp(static_cast<float>(ElapsedSinceStartMs) / PullDurationMs, 0.f, 1.f);
		const float PrevLinearFraction = FMath::Clamp(static_cast<float>(ElapsedSinceStartMs - DeltaSeconds * 1000.f) / PullDurationMs, 0.f, 1.f);

		const FVector DesiredLocation     = FMath::Lerp(StartLocation, PathStartLocation, ApplyTimeMapping(LinearFraction));
		const FVector PrevDesiredLocation = FMath::Lerp(StartLocation, PathStartLocation, ApplyTimeMapping(PrevLinearFraction));

		Velocity = ComputeTrackingVelocity(DesiredLocation, PrevDesiredLocation, CurrentLocation, DeltaSeconds);
	}
	else
	{
		if (GrindElapsedSeconds < 0.0)
		{
			// 悬停段：锁在折线起点抵住重力，等对侧的效果生效
			const FVector DesiredLocation = ComputeTargetLocation(0.0, Tangent, SurfaceNormal);
			Velocity                      = ComputeHoldVelocity(DesiredLocation, CurrentLocation, DeltaSeconds);
		}
		else
		{
			const double TotalLength   = ComputePathTotalLength();
			const double GrindDuration = ComputeEffectiveDurationSeconds();

			if (GrindElapsedSeconds >= GrindDuration)
			{
				// 速度耗尽、走完折线或到达时长硬上限：推进自然结束，甩出由服务器另行调度
				DurationMs = 0.f;
				return false;
			}

			const double TraveledDistance = YanWallGrindPath::ComputeTraveledDistance(EntrySpeed, Deceleration, GrindElapsedSeconds, TotalLength);
			const double PrevDistance     = YanWallGrindPath::ComputeTraveledDistance(EntrySpeed, Deceleration, GrindElapsedSeconds - DeltaSeconds, TotalLength);

			FVector        PrevTangent;
			FVector        PrevNormal;
			const FVector  DesiredLocation     = ComputeTargetLocation(TraveledDistance, Tangent, SurfaceNormal);
			const FVector  PrevDesiredLocation = ComputeTargetLocation(PrevDistance, PrevTangent, PrevNormal);

			Velocity = ComputeTrackingVelocity(DesiredLocation, PrevDesiredLocation, CurrentLocation, DeltaSeconds);
		}
	}

	OutProposedMove.MixMode         = MixMode;
	OutProposedMove.PreferredMode   = (!PreferredGrindMode.IsNone() && StartState.SyncState.MovementMode != PreferredGrindMode)
		? PreferredGrindMode
		: NAME_None;
	OutProposedMove.LinearVelocity  = Velocity;
	OutProposedMove.bHasDirIntent   = !Velocity.IsNearlyZero();
	OutProposedMove.DirectionIntent = OutProposedMove.bHasDirIntent ? Velocity.GetSafeNormal() : FVector::ZeroVector;

	if (bControlOrientation)
	{
		OutProposedMove.AngularVelocityDegrees = ComputeAngularVelocity(SyncState->GetOrientation_WorldSpace(), Tangent, SurfaceNormal, DeltaSeconds);
	}

	return true;
}

float FYanLayeredMove_WallGrind::ApplyTimeMapping(float LinearFraction) const
{
	return FMath::Pow(LinearFraction, EaseExponent);
}

FVector FYanLayeredMove_WallGrind::ComputeTargetLocation(double Distance, FVector& OutTangent, FVector& OutSurfaceNormal) const
{
	FVector PathLocation;
	if (UsesSurfacePath())
	{
		if (!YanWallGrindPath::EvaluateSurfaceAtDistance(SurfacePath, Distance, PathLocation, OutTangent, OutSurfaceNormal))
		{
			return PathLocation;
		}
		return PathLocation + YanWallGrindPath::TransformSurfaceFrameOffset(OutTangent, OutSurfaceNormal, PathFrameOffset);
	}

	if (!YanWallGrindPath::EvaluateAtDistance(Path, Distance, PathLocation, OutTangent))
	{
		OutSurfaceNormal = FVector::UpVector;
		return PathLocation;
	}

	const FVector Outward = FVector::CrossProduct(OutTangent, FVector::UpVector).GetSafeNormal();
	OutSurfaceNormal = Outward.IsNearlyZero() ? FVector::UpVector : Outward;
	return PathLocation + YanWallGrindPath::TransformFrameOffset(OutTangent, PathFrameOffset);
}

FVector FYanLayeredMove_WallGrind::ComputeTrackingVelocity(const FVector& DesiredLocation, const FVector& PreviousDesiredLocation, const FVector& CurrentLocation, float DeltaSeconds) const
{
	// 速度由位置差反推：期望位置停止前移后，本式自然收敛到零
	FVector Velocity = (DesiredLocation - CurrentLocation) / DeltaSeconds;

	if (bRestrictSpeedToExpected && !Velocity.IsNearlyZero(UE_KINDA_SMALL_NUMBER))
	{
		// 理论速度取自「上一步期望位置到本步期望位置」，与角色实际被阻挡与否无关
		const float ExpectedSpeed = static_cast<float>(((DesiredLocation - PreviousDesiredLocation) / DeltaSeconds).Size());

		if (Velocity.SizeSquared() > FMath::Square(ExpectedSpeed + YanWallGrind::SpeedErrorAllowance))
		{
			Velocity = Velocity.GetSafeNormal() * ExpectedSpeed;
		}
	}

	return Velocity;
}

FVector FYanLayeredMove_WallGrind::ComputeHoldVelocity(const FVector& DesiredLocation, const FVector& CurrentLocation, float DeltaSeconds) const
{
	FVector Velocity = (DesiredLocation - CurrentLocation) / DeltaSeconds;

	if (MaxHoldSpeed > 0.f && Velocity.SizeSquared() > FMath::Square(MaxHoldSpeed))
	{
		Velocity = Velocity.GetSafeNormal() * MaxHoldSpeed;
	}

	return Velocity;
}

FVector FYanLayeredMove_WallGrind::ComputeAngularVelocity(const FRotator& CurrentOrientation, const FVector& Tangent, const FVector& SurfaceNormal, float DeltaSeconds) const
{
	FVector Heading2D = Tangent.GetSafeNormal2D();
	if (Heading2D.IsNearlyZero())
	{
		Heading2D = (-SurfaceNormal).GetSafeNormal2D();
	}
	if (Heading2D.IsNearlyZero())
	{
		return FVector::ZeroVector;
	}

	// 贴墙摩擦期间采用安全高角速度（1800°/s + 0.5° 死区）快速对齐切线朝向，避免慢速转身同时防止 ±180° 角速度震荡。
	constexpr float SafeFastTurnRateDegPerSec = 1800.0f;
	constexpr float YawDeadzoneDegrees        = 0.5f;
	const float TargetYaw   = Heading2D.Rotation().Yaw + YawOffsetFromTangent;
	const float DeltaYaw    = FRotator::NormalizeAxis(TargetYaw - CurrentOrientation.Yaw);
	const float MaxTurnRate = FMath::Max(TurnRateDegrees, SafeFastTurnRateDegPerSec);
	const float YawRate     = (FMath::Abs(DeltaYaw) < YawDeadzoneDegrees)
		                          ? 0.0f
		                          : FMath::Clamp(DeltaYaw / DeltaSeconds, -MaxTurnRate, MaxTurnRate);

	return FVector(0.f, 0.f, YawRate);
}

bool FYanLayeredMove_WallGrind::IsFinished(double CurrentSimTimeMs) const
{
	return bSessionEnded || Super::IsFinished(CurrentSimTimeMs);
}

FLayeredMoveBase* FYanLayeredMove_WallGrind::Clone() const
{
	return new FYanLayeredMove_WallGrind(*this);
}

void FYanLayeredMove_WallGrind::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	// 兼容旧版 2D 折线序列化
	uint8 NumPathPoints = Ar.IsLoading() ? 0 : static_cast<uint8>(FMath::Min(Path.Num(), YanMoverInputs::MaxWallGrindPathPoints));
	Ar << NumPathPoints;

	if (Ar.IsLoading())
	{
		Path.SetNum(NumPathPoints);
	}
	for (uint8 PointIndex = 0; PointIndex < NumPathPoints; ++PointIndex)
	{
		SerializePackedVector<10, 24>(Path[PointIndex], Ar);
	}
	if (Ar.IsLoading() && Path.Num() > YanMoverInputs::MaxWallGrindPathPoints)
	{
		Path.SetNum(YanMoverInputs::MaxWallGrindPathPoints);
	}

	// 新版 3D 表面标架折线序列化
	uint8 NumSurfacePoints = Ar.IsLoading() ? 0 : static_cast<uint8>(FMath::Min(SurfacePath.Num(), YanMoverInputs::MaxWallDragSurfacePoints));
	Ar << NumSurfacePoints;

	if (Ar.IsLoading())
	{
		SurfacePath.SetNum(NumSurfacePoints);
	}
	for (uint8 PointIndex = 0; PointIndex < NumSurfacePoints; ++PointIndex)
	{
		SurfacePath[PointIndex].NetSerialize(Ar);
	}
	if (Ar.IsLoading() && SurfacePath.Num() > YanMoverInputs::MaxWallDragSurfacePoints)
	{
		SurfacePath.SetNum(YanMoverInputs::MaxWallDragSurfacePoints);
	}

	uint8 SurfaceTypeValue = static_cast<uint8>(SurfaceType);
	Ar << SurfaceTypeValue;
	if (Ar.IsLoading())
	{
		SurfaceType = SurfaceTypeValue <= static_cast<uint8>(ESurfaceDragType::Ceiling)
			? static_cast<ESurfaceDragType>(SurfaceTypeValue)
			: ESurfaceDragType::Wall;
	}

	SerializePackedVector<10, 24>(StartLocation, Ar);
	SerializePackedVector<10, 24>(PathFrameOffset, Ar);

	Ar << GrindStartSimTimeMs;
	Ar << BreakFreeUnlockSimTimeMs;
	Ar << EntrySpeed;
	Ar << Deceleration;
	Ar << MaxGrindDurationSeconds;
	Ar << PullDurationMs;
	Ar << EaseExponent;
	Ar << MaxHoldSpeed;
	Ar << YawOffsetFromTangent;
	Ar << TurnRateDegrees;

	Ar.SerializeBits(&bRestrictSpeedToExpected, 1);
	Ar.SerializeBits(&bControlOrientation, 1);
	Ar.SerializeBits(&bCanBreakFree, 1);
	Ar.SerializeBits(&bEndOnGrindIntentCleared, 1);
	Ar << SessionId << ServerStepMs << StartFrame << ScheduledStartSimTimeMs;
	UPackageMap::StaticSerializeName(Ar, PreferredGrindMode);
	Ar.SerializeBits(&bIsAttacker, 1);
	Ar.SerializeBits(&bSessionEnded, 1);
}

UScriptStruct* FYanLayeredMove_WallGrind::GetScriptStruct() const
{
	return FYanLayeredMove_WallGrind::StaticStruct();
}

FString FYanLayeredMove_WallGrind::ToSimpleString() const
{
	return FString::Printf(TEXT("WallGrind"));
}

void FYanLayeredMove_WallGrind::AddReferencedObjects(class FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}

bool FWallGrindEndEffect::ApplyMovementEffect(FApplyMovementEffectParams& Params, FMoverSyncState& OutputState)
{
	FApplyMovementEffectParams_Async AsyncParams{};
	return ApplyMovementEffect_Async(AsyncParams, OutputState);
}

bool FWallGrindEndEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState)
{
	if (SessionId == 0)
	{
		return false;
	}

	bool bChanged = false;
	for (const auto* Moves : {&OutputState.LayeredMoves.GetActiveMoves(), &OutputState.LayeredMoves.GetQueuedMoves()})
	{
		for (const TSharedPtr<FLayeredMoveBase>& Move : *Moves)
		{
			if (Move && Move->GetScriptStruct() == FYanLayeredMove_WallGrind::StaticStruct())
			{
				auto& Grind = static_cast<FYanLayeredMove_WallGrind&>(*Move);
				if (Grind.SessionId == SessionId && !Grind.bSessionEnded)
				{
					Grind.bSessionEnded = true;
					bChanged = true;
				}
			}
		}
	}
	return bChanged;
}

FInstantMovementEffect* FWallGrindEndEffect::Clone() const
{
	return new FWallGrindEndEffect(*this);
}

void FWallGrindEndEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	Ar << SessionId;
}

UScriptStruct* FWallGrindEndEffect::GetScriptStruct() const
{
	return StaticStruct();
}
