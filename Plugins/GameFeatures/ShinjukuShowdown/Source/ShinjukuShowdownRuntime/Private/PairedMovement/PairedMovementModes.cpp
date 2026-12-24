#include "PairedMovement/PairedMovementModes.h"

#include "ChaosMover/ChaosCompositeMovementMode.h"
#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Character/Settings/SharedChaosCharacterMovementSettings.h"
#include "ChaosMover/Utilities/ChaosMoverQueryUtils.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoveLibrary/WaterMovementUtils.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "PairedMovement/PairedMovementSimulation.h"
#include "PairedMovementWallProbeInternal.h"
#include "Physics/GenericPhysicsInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedMovementModes)

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementModes, Log, All);

namespace UE::PairedMovement::Private
{
	FVector ComputeControlRightWorld(const FCharacterDefaultInputs* CharacterInputs)
	{
		if (!CharacterInputs)
		{
			return FVector::ZeroVector;
		}
		const FRotator YawRot(0.0, CharacterInputs->ControlRotation.Yaw, 0.0);
		return YawRot.RotateVector(FVector::RightVector).GetSafeNormal2D();
	}

	FVector ComputeControlForwardWorld(const FCharacterDefaultInputs* CharacterInputs)
	{
		if (!CharacterInputs)
		{
			return FVector::ZeroVector;
		}
		const FRotator YawRot(0.0, CharacterInputs->ControlRotation.Yaw, 0.0);
		return YawRot.Vector().GetSafeNormal2D();
	}

	bool ProbeForwardWall_PhysicsThread(
		const UChaosMoverSimulation* Simulation,
		const FVector& StartLocation,
		const FVector& TravelDirection,
		const FPairedWallDragParams& WallParams,
		FVector& OutHitNormal)
	{
		OutHitNormal = FVector::ZeroVector;
		if (!Simulation)
		{
			return false;
		}

		const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
		if (!SimInputs || !SimInputs->World)
		{
			return false;
		}

		const FVector DirHoriz = TravelDirection.GetSafeNormal2D();
		if (DirHoriz.IsNearlyZero())
		{
			return false;
		}

		const float ProbeRadius = FMath::Max(WallParams.WallProbeRadiusCm, 6.0f);
		const double SweepDist = FMath::Max(10.0, static_cast<double>(WallParams.WallDetectDistanceCm) - static_cast<double>(ProbeRadius));
		const FVector SweepEnd = StartLocation + DirHoriz * SweepDist;

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		TArray<FHitResult> Hits;
		if (!Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs->World,
				ProbeRadius,
				Hits,
				StartLocation,
				SweepEnd,
				SimInputs->CollisionChannel,
				SimInputs->CollisionQueryParams,
				SimInputs->CollisionResponseParams,
				ObjectParams))
		{
			return false;
		}

		float EarliestTime = 2.0f;
		bool bFoundWall = false;
		for (const FHitResult& Hit : Hits)
		{
			if (!Hit.bBlockingHit && !Hit.bStartPenetrating)
			{
				continue;
			}
			const FVector HitNormal = Hit.ImpactNormal.GetSafeNormal();
			if (!PairedMovementMath::IsWallSurfaceNormal(HitNormal, WallParams.WallMaxNormalZ))
			{
				continue;
			}
			if (FVector::DotProduct(DirHoriz, HitNormal.GetSafeNormal2D()) > static_cast<double>(WallParams.WallMaxApproachDot))
			{
				continue;
			}
			const float EffectiveTime = Hit.bStartPenetrating ? 0.0f : Hit.Time;
			if (EffectiveTime < EarliestTime)
			{
				EarliestTime = EffectiveTime;
				OutHitNormal = HitNormal;
				bFoundWall = true;
			}
		}

		return bFoundWall;
	}
}

namespace
{
	using namespace UE::PairedMovement::Private;

	FWallProbeResult ProbeTrackedWall_PhysicsThread(
		const UChaosMoverSimulation* Simulation,
		const FVector& CurrentLocation,
		const FVector& CurrentDirection,
		const FPairedMovementSyncState& PairedState,
		const int32 ServerFrame,
		const float DeltaSeconds)
	{
		FWallProbeResult Result;
		Result.ServerFrame = ServerFrame;
		Result.SessionId = PairedState.SessionId;
		Result.EffectiveWallNormal = PairedState.WallNormal.GetSafeNormal();

		if (!Simulation || Result.EffectiveWallNormal.IsNearlyZero())
		{
			return Result;
		}

		const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
		if (!SimInputs || !SimInputs->World)
		{
			return Result;
		}

		const FPairedWallDragParams& WallParams = PairedState.Params.WallParams;
		const float ProbeRadius = FMath::Max(WallParams.WallProbeRadiusCm, 6.0f);
		const float DesiredStandOff = PairedMovementMath::ComputeLeaderWallStandOffDistance(
			SimInputs->PawnCollisionRadius, PairedState.WallState, WallParams);
		const double MinTurnCos = FMath::Cos(FMath::DegreesToRadians(static_cast<double>(FMath::Clamp(WallParams.MaxWallTurnDegreesPerStep, 5.0f, 85.0f))));

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		// 1. 沿 -WallNormal 侧向探测当前附着墙面，持续追踪弧面与平缓折角法线（保底覆盖入墙探测距离，防首帧尚在拉近途中误判失墙）。
		const double LateralReachCm = FMath::Max(
			static_cast<double>(DesiredStandOff) + static_cast<double>(WallParams.WallMaintainProbeExtraCm),
			static_cast<double>(WallParams.WallDetectDistanceCm) + 10.0);
		const double LateralSweepDist = FMath::Max(20.0, LateralReachCm - static_cast<double>(ProbeRadius));
		const FVector LateralSweepEnd = CurrentLocation - Result.EffectiveWallNormal * LateralSweepDist;

		TArray<FHitResult> LateralHits;
		if (Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs->World,
				ProbeRadius,
				LateralHits,
				CurrentLocation,
				LateralSweepEnd,
				SimInputs->CollisionChannel,
				SimInputs->CollisionQueryParams,
				SimInputs->CollisionResponseParams,
				ObjectParams))
		{
			float EarliestTime = 2.0f;
			for (const FHitResult& Hit : LateralHits)
			{
				if (!Hit.bBlockingHit && !Hit.bStartPenetrating)
				{
					continue;
				}
				const FVector HitNormal = Hit.ImpactNormal.GetSafeNormal();
				if (!PairedMovementMath::IsWallSurfaceNormal(HitNormal, WallParams.WallMaxNormalZ))
				{
					continue;
				}
				if (FVector::DotProduct(HitNormal, Result.EffectiveWallNormal) < MinTurnCos)
				{
					continue;
				}
				const float EffectiveTime = Hit.bStartPenetrating ? 0.0f : Hit.Time;
				if (EffectiveTime < EarliestTime)
				{
					EarliestTime = EffectiveTime;
					Result.bHasWallContact = true;
					// 对微小网格法线接缝做轻量平滑，同时保持弧面弯折即时跟手。
					const FVector PrevNormal = PairedState.WallNormal.GetSafeNormal();
					Result.EffectiveWallNormal = (FVector::DotProduct(PrevNormal, HitNormal) > 0.9995)
						? HitNormal
						: FMath::Lerp(PrevNormal, HitNormal, 0.5).GetSafeNormal();
					Result.WallDistance = FVector::DotProduct(CurrentLocation - Hit.ImpactPoint, HitNormal);
				}
			}
		}

		// 2. 沿当前推进切向做前探：若前方出现平缓内折墙则顺滑转入新法线；若为锐角死角内凹墙则标记离墙。
		const FVector UnitDir = CurrentDirection.GetSafeNormal();
		if (!UnitDir.IsNearlyZero())
		{
			float WallMinSpeed = 0.0f;
			float WallMaxSpeed = 0.0f;
			float WallAccel = 0.0f;
			PairedMovementMath::ResolveSpeedProfile(PairedState.WallState, PairedState.Params, WallMinSpeed, WallMaxSpeed, WallAccel);
			const double WallSpeed = static_cast<double>(PairedMovementMath::AdvanceSpeed(
				PairedState.CurrentSpeed, WallMinSpeed, WallMaxSpeed, WallAccel, DeltaSeconds));
			const double StepDist = WallSpeed * static_cast<double>(FMath::Max(DeltaSeconds, 0.0f));
			const double ForwardSweepDist = FMath::Max(
				16.0,
				static_cast<double>(SimInputs->PawnCollisionRadius) + StepDist + 20.0 - static_cast<double>(ProbeRadius));
			const FVector ForwardSweepEnd = CurrentLocation + UnitDir * ForwardSweepDist;

			TArray<FHitResult> ForwardHits;
			if (Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
					SimInputs->World,
					ProbeRadius,
					ForwardHits,
					CurrentLocation,
					ForwardSweepEnd,
					SimInputs->CollisionChannel,
					SimInputs->CollisionQueryParams,
					SimInputs->CollisionResponseParams,
					ObjectParams))
			{
				const FVector PrevNormal = PairedState.WallNormal.GetSafeNormal();
				for (const FHitResult& Hit : ForwardHits)
				{
					if (!Hit.bBlockingHit && !Hit.bStartPenetrating)
					{
						continue;
					}
					const FVector HitNormal = Hit.ImpactNormal.GetSafeNormal();
					if (!PairedMovementMath::IsWallSurfaceNormal(HitNormal, WallParams.WallMaxNormalZ))
					{
						continue;
					}
					// 仅处理真正迎面阻挡当前前进方向的墙面（排除正在侧滑的本墙面微凹凸）。
					if (FVector::DotProduct(HitNormal, UnitDir) >= -0.45)
					{
						continue;
					}
					if (FVector::DotProduct(HitNormal, PrevNormal) >= MinTurnCos)
					{
						Result.bHasWallContact = true;
						Result.EffectiveWallNormal = FMath::Lerp(PrevNormal, HitNormal, 0.5).GetSafeNormal();
						Result.WallDistance = FVector::DotProduct(CurrentLocation - Hit.ImpactPoint, HitNormal);
					}
					else
					{
						Result.bBlockedBySharpCorner = true;
						break;
					}
				}
			}
		}

		return Result;
	}

	FVector ClampAnchorAgainstWorld_PhysicsThread(
		const UChaosMoverSimulation* Simulation,
		const FVector& LeaderEndLocation,
		const FVector& DesiredAnchor)
	{
		if (!Simulation || DesiredAnchor.Equals(LeaderEndLocation, 1.0))
		{
			return DesiredAnchor;
		}

		const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
		if (!SimInputs || !SimInputs->World)
		{
			return DesiredAnchor;
		}

		const float ProbeRadius = FMath::Max(SimInputs->PawnCollisionRadius, 18.0f);
		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		TArray<FHitResult> Hits;
		if (!Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs->World,
				ProbeRadius,
				Hits,
				LeaderEndLocation,
				DesiredAnchor,
				SimInputs->CollisionChannel,
				SimInputs->CollisionQueryParams,
				SimInputs->CollisionResponseParams,
				ObjectParams))
		{
			return DesiredAnchor;
		}

		float EarliestTime = 2.0f;
		FVector ClampedAnchor = DesiredAnchor;
		for (const FHitResult& Hit : Hits)
		{
			if (!Hit.bBlockingHit || Hit.bStartPenetrating)
			{
				continue;
			}
			if (Hit.Time < EarliestTime)
			{
				const FVector HitNormal = Hit.ImpactNormal.GetSafeNormal();
				if (!HitNormal.IsNearlyZero())
				{
					EarliestTime = Hit.Time;
					ClampedAnchor = Hit.Location + HitNormal * 2.0;
				}
			}
		}

		return ClampedAnchor;
	}

	FVector ClampVelocityAgainstWorld_PhysicsThread(
		const UChaosMoverSimulation* Simulation,
		const FVector& StartLocation,
		const FVector& DesiredVelocity,
		const float DeltaSeconds)
	{
		if (!Simulation || DeltaSeconds <= UE_SMALL_NUMBER || DesiredVelocity.IsNearlyZero())
		{
			return DesiredVelocity;
		}

		const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
		if (!SimInputs || !SimInputs->World)
		{
			return DesiredVelocity;
		}

		const FVector StepDelta = DesiredVelocity * static_cast<double>(DeltaSeconds);
		const double StepDist = StepDelta.Size();
		if (StepDist <= UE_KINDA_SMALL_NUMBER)
		{
			return DesiredVelocity;
		}

		constexpr float ClearanceCm = 4.0f;
		const float ProbeRadius = FMath::Max(SimInputs->PawnCollisionRadius, 18.0f);
		const FVector StepDir = StepDelta / StepDist;
		const FVector SweepEnd = StartLocation + StepDir * (StepDist + static_cast<double>(ClearanceCm));

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		TArray<FHitResult> Hits;
		if (!Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(
				SimInputs->World,
				ProbeRadius,
				Hits,
				StartLocation,
				SweepEnd,
				SimInputs->CollisionChannel,
				SimInputs->CollisionQueryParams,
				SimInputs->CollisionResponseParams,
				ObjectParams))
		{
			return DesiredVelocity;
		}

		FVector ClampedVelocity = DesiredVelocity;
		for (const FHitResult& Hit : Hits)
		{
			if (!Hit.bBlockingHit && !Hit.bStartPenetrating)
			{
				continue;
			}

			const FVector HitNormal = Hit.ImpactNormal.GetSafeNormal();
			if (HitNormal.IsNearlyZero())
			{
				continue;
			}

			const double NormalSpeed = FVector::DotProduct(ClampedVelocity, HitNormal);
			if (NormalSpeed >= 0.0)
			{
				continue;
			}

			if (Hit.bStartPenetrating)
			{
				const double DepenSpeed = (HitNormal.Z > 0.65)
					? 0.0
					: FMath::Clamp(static_cast<double>(Hit.PenetrationDepth) / static_cast<double>(DeltaSeconds), 0.0, 250.0);
				ClampedVelocity = (ClampedVelocity - HitNormal * NormalSpeed) + HitNormal * DepenSpeed;
			}
			else
			{
				const double SafeApproach = FMath::Max(0.0, static_cast<double>(Hit.Distance) - static_cast<double>(ClearanceCm));
				const double MaxIntoWallSpeed = SafeApproach / static_cast<double>(DeltaSeconds);
				if (-NormalSpeed > MaxIntoWallSpeed)
				{
					ClampedVelocity -= HitNormal * (NormalSpeed + MaxIntoWallSpeed);
				}
			}
		}

		return ClampedVelocity;
	}

	void UpdateAirFloorBlackboard(
		UChaosMoverSimulation* Simulation,
		const UBaseMovementMode* Mode,
		const FMoverDefaultSyncState& StartingSyncState,
		const FChaosMoverSimulationDefaultInputs& DefaultSimInputs,
		const FVector& ProposedDeltaPos)
	{
		UMoverBlackboard* SimBlackboard = Simulation ? Simulation->GetBlackboard_Mutable() : nullptr;
		if (!SimBlackboard || !DefaultSimInputs.World)
		{
			return;
		}

		const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(Mode);
		const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;
		const float QueryRadius = FloorInterface ? FloorInterface->GetFloorQueryRadius() : 0.0f;
		const float MaxSlopeCos = FloorInterface ? FloorInterface->GetMaxWalkSlopeCosine() : 0.707f;

		FFloorCheckResult FloorResult;
		FWaterCheckResult WaterResult;
		UE::ChaosMover::Utils::FFloorSweepParams SweepParams{
			.ResponseParams = DefaultSimInputs.CollisionResponseParams,
			.QueryParams = DefaultSimInputs.CollisionQueryParams,
			.Location = StartingSyncState.GetLocation_WorldSpace(),
			.DeltaPos = ProposedDeltaPos,
			.UpDir = DefaultSimInputs.UpDir,
			.World = DefaultSimInputs.World,
			.QueryDistance = 1.5f * ExpectedFloorDist,
			.QueryRadius = QueryRadius,
			.MaxWalkSlopeCosine = MaxSlopeCos,
			.TargetHeight = ExpectedFloorDist,
			.CollisionChannel = DefaultSimInputs.CollisionChannel
		};

		UE::ChaosMover::Utils::FloorSweep_Internal(SweepParams, FloorResult, WaterResult);
		SimBlackboard->Set(CommonBlackboard::LastFloorResult, FloorResult);
		SimBlackboard->Set(CommonBlackboard::LastWaterResult, WaterResult);
		SimBlackboard->Set(UE::ChaosMover::Blackboard::GroundDynamicsInfo, UE::ChaosMover::FGroundDynamicsInfo(FloorResult));
	}
}

const FName UChaosPairedMoveGroundMode::ModeName(TEXT("PairedMoveGround"));
const FName UChaosPairedMoveAirMode::ModeName(TEXT("PairedMoveAir"));
const FName UChaosPairedMoveWallMode::ModeName(TEXT("PairedMoveWall"));
const FName UChaosPairedHoldMode::ModeName(TEXT("PairedHold"));
const FName UChaosPairedFollowMode::ModeName(TEXT("PairedFollow"));

UChaosPairedMoveGroundMode::UChaosPairedMoveGroundMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	// 清空父类自带的 WalkingSource 与默认 FallingCheck，改由本模式直接生成速度并管理地空/贴墙/退出转换。
	MoveSource = nullptr;
	Transitions.Reset();

	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Leader);

	Transitions.Add(CreateDefaultSubobject<UChaosPairedMovementExitCheck>(TEXT("PairedGroundExitCheck")));
	Transitions.Add(CreateDefaultSubobject<UChaosPairedToWallCheck>(TEXT("PairedGroundToWallCheck")));
	Transitions.Add(CreateDefaultSubobject<UChaosPairedGroundToAirCheck>(TEXT("PairedGroundToAirCheck")));
}

void UChaosPairedMoveGroundMode::GenerateMove_Implementation(
	const FMoverSimContext& SimContext,
	const FMoverTickStartData& StartState,
	const FMoverTimeStep& TimeStep,
	FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	if (!Simulation)
	{
		return;
	}

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FPairedMovementSyncState* PairedState = StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || !StartingSyncState || !PairedState
		|| PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(TimeStep)
		|| DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FCharacterDefaultInputs* CharacterInputs = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;

	FVector NextDirection = FVector::ForwardVector;
	FVector HorizontalVelocity = FVector::ZeroVector;
	float UnusedNextSpeed = 0.0f;
	PairedMovementMath::ComputeControlledHorizontalStep(
		PairedState->TravelDirection,
		PairedState->CurrentSpeed,
		MoveInputWorld,
		PairedState->Params,
		DeltaSeconds,
		NextDirection,
		HorizontalVelocity,
		UnusedNextSpeed);

	// 读取上一帧地面法线，沿可站立坡面切向投影速度，实现沿地面平滑爬坡/下坡推进。
	FVector ProposedVelocity = HorizontalVelocity;
	UMoverBlackboard* SimBlackboard = Simulation->GetBlackboard_Mutable();
	FFloorCheckResult LastFloorResult;
	if (SimBlackboard && SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, LastFloorResult) && LastFloorResult.IsWalkableFloor())
	{
		const FVector UpDir = DefaultSimInputs->UpDir;
		const FVector FloorNormal = LastFloorResult.HitResult.ImpactNormal.GetSafeNormal();
		if (bMaintainHorizontalGroundVelocity)
		{
			const double CosAngle = FVector::DotProduct(UpDir, FloorNormal);
			if (CosAngle > UE_SMALL_NUMBER)
			{
				ProposedVelocity -= UpDir * (FVector::DotProduct(ProposedVelocity, FloorNormal) / CosAngle);
			}
		}
		else
		{
			const FVector Projected = FVector::VectorPlaneProject(ProposedVelocity, FloorNormal).GetSafeNormal();
			if (!Projected.IsNearlyZero())
			{
				ProposedVelocity = Projected * HorizontalVelocity.Size();
			}
		}
	}

	const float TargetYaw = static_cast<float>(NextDirection.Rotation().Yaw);
	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetYaw,
		PairedState->Params.MaxTurnRateDegPerSec,
		DeltaSeconds,
		0.05f,
		PairedState->Params.TurnInterpSpeed);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.bHasDirIntent = true;
	OutProposedMove.DirectionIntent = NextDirection;
	OutProposedMove.LinearVelocity = ProposedVelocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);

	// 复用引擎 Walking 落点地面扫描与不可行走面约束，更新黑板供同帧 GroundToAirCheck 与 WalkingExecutor 消费。
	if (SimBlackboard)
	{
		const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(this);
		const TStrongObjectPtr<const USharedChaosCharacterMovementSettings> SharedSettingsStrong = SharedSettingsWeakPtr.Pin();
		const float MaxStepHeight = SharedSettingsStrong ? SharedSettingsStrong->MaxStepHeight : 45.0f;
		const float MaxWalkSlopeCos = SharedSettingsStrong
			? SharedSettingsStrong->GetMaxWalkableSlopeCosine()
			: (FloorInterface ? FloorInterface->GetMaxWalkSlopeCosine() : 0.707f);

		FVector OutDeltaPos = FVector::ZeroVector;
		FFloorCheckResult FloorResult;
		FWaterCheckResult WaterResult;
		const UE::ChaosMover::Utils::FWalkingFloorCheckParams CheckParams{
			.TargetHeight = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f,
			.QueryRadius = FloorInterface ? FloorInterface->GetGroundQueryRadius() : 30.0f,
			.MaxStepHeight = MaxStepHeight,
			.MaxWalkSlopeCosine = MaxWalkSlopeCos
		};
		UE::ChaosMover::Utils::GetFloorAndCheckMovement(
			*StartingSyncState,
			OutProposedMove,
			*DefaultSimInputs,
			DeltaSeconds,
			CheckParams,
			FloorResult,
			WaterResult,
			OutDeltaPos);

		OutProposedMove.LinearVelocity = OutDeltaPos / DeltaSeconds;
		SimBlackboard->Set(CommonBlackboard::LastFloorResult, FloorResult);
		SimBlackboard->Set(UE::ChaosMover::Blackboard::GroundDynamicsInfo, UE::ChaosMover::FGroundDynamicsInfo(FloorResult));
		SimBlackboard->Set(CommonBlackboard::LastWaterResult, WaterResult);
	}
}

void UChaosPairedMoveGroundMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FPairedMovementSyncState* PairedState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!StartingSyncState || !PairedState || PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(Params.TimeStep))
	{
		return;
	}

	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		const FCharacterDefaultInputs* CharacterInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
		const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
		FVector NextDirection = PairedState->TravelDirection;
		FVector UnusedVelocity = FVector::ZeroVector;
		float NextSpeed = PairedState->CurrentSpeed;
		PairedMovementMath::ComputeControlledHorizontalStep(
			PairedState->TravelDirection,
			PairedState->CurrentSpeed,
			MoveInputWorld,
			PairedState->Params,
			DeltaSeconds,
			NextDirection,
			UnusedVelocity,
			NextSpeed);
		PairedState->TravelDirection = NextDirection;
		PairedState->CurrentSpeed = NextSpeed;
		if (PairedState->WallReenterCooldownFrames > 0)
		{
			--PairedState->WallReenterCooldownFrames;
		}
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosPairedMoveAirMode::UChaosPairedMoveAirMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	MoveSource = nullptr;
	Transitions.Reset();

	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Leader);

	Transitions.Add(CreateDefaultSubobject<UChaosPairedMovementExitCheck>(TEXT("PairedAirExitCheck")));
	Transitions.Add(CreateDefaultSubobject<UChaosPairedToWallCheck>(TEXT("PairedAirToWallCheck")));
	Transitions.Add(CreateDefaultSubobject<UChaosPairedAirToGroundCheck>(TEXT("PairedAirToGroundCheck")));
}

void UChaosPairedMoveAirMode::GenerateMove_Implementation(
	const FMoverSimContext& SimContext,
	const FMoverTickStartData& StartState,
	const FMoverTimeStep& TimeStep,
	FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	if (!Simulation)
	{
		return;
	}

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FPairedMovementSyncState* PairedState = StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || !StartingSyncState || !PairedState
		|| PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(TimeStep)
		|| DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FCharacterDefaultInputs* CharacterInputs = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;

	FVector NextDirection = FVector::ForwardVector;
	FVector HorizontalVelocity = FVector::ZeroVector;
	float UnusedNextSpeed = 0.0f;
	PairedMovementMath::ComputeControlledHorizontalStep(
		PairedState->TravelDirection,
		PairedState->CurrentSpeed,
		MoveInputWorld,
		PairedState->Params,
		DeltaSeconds,
		NextDirection,
		HorizontalVelocity,
		UnusedNextSpeed);

	// 空中无重力水平推进，同时对墙体/障碍执行安全速度钳制，避免高速穿墙。
	HorizontalVelocity = ClampVelocityAgainstWorld_PhysicsThread(
		Simulation, StartingSyncState->GetLocation_WorldSpace(), HorizontalVelocity, DeltaSeconds);

	const float TargetYaw = static_cast<float>(NextDirection.Rotation().Yaw);
	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetYaw,
		PairedState->Params.MaxTurnRateDegPerSec,
		DeltaSeconds,
		0.05f,
		PairedState->Params.TurnInterpSpeed);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.bHasDirIntent = true;
	OutProposedMove.DirectionIntent = NextDirection;
	OutProposedMove.LinearVelocity = HorizontalVelocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);

	// 刷新脚下地面扫描，供同帧 UChaosPairedAirToGroundCheck 检测是否接触可站立地面。
	UpdateAirFloorBlackboard(Simulation, this, *StartingSyncState, *DefaultSimInputs, HorizontalVelocity * DeltaSeconds);
}

void UChaosPairedMoveAirMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FPairedMovementSyncState* PairedState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!StartingSyncState || !PairedState || PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(Params.TimeStep))
	{
		return;
	}

	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		const FCharacterDefaultInputs* CharacterInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
		const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
		FVector NextDirection = PairedState->TravelDirection;
		FVector UnusedVelocity = FVector::ZeroVector;
		float NextSpeed = PairedState->CurrentSpeed;
		PairedMovementMath::ComputeControlledHorizontalStep(
			PairedState->TravelDirection,
			PairedState->CurrentSpeed,
			MoveInputWorld,
			PairedState->Params,
			DeltaSeconds,
			NextDirection,
			UnusedVelocity,
			NextSpeed);
		PairedState->TravelDirection = NextDirection;
		PairedState->CurrentSpeed = NextSpeed;
		if (PairedState->WallReenterCooldownFrames > 0)
		{
			--PairedState->WallReenterCooldownFrames;
		}
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosPairedMoveWallMode::UChaosPairedMoveWallMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	MoveSource = nullptr;
	Transitions.Reset();

	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Leader);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Wall);
	// 贴墙拖行借用 UChaosCharacterAirExecutor 实现无重力 3D 表面运动，移除坠落/飞行标签防 ABP 误切 Falling。
	GameplayTags.RemoveTag(Mover_IsInAir);
	GameplayTags.RemoveTag(Mover_IsFlying);

	Transitions.Add(CreateDefaultSubobject<UChaosPairedMovementExitCheck>(TEXT("PairedWallExitCheck")));
	Transitions.Add(CreateDefaultSubobject<UChaosPairedWallToFreeCheck>(TEXT("PairedWallToFreeCheck")));
}

void UChaosPairedMoveWallMode::GenerateMove_Implementation(
	const FMoverSimContext& SimContext,
	const FMoverTickStartData& StartState,
	const FMoverTimeStep& TimeStep,
	FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	if (!Simulation)
	{
		return;
	}

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FPairedMovementSyncState* PairedState = StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || !StartingSyncState || !PairedState
		|| PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(TimeStep)
		|| !PairedState->IsOnWall()
		|| DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	// 贴墙终结悬停演出期：保持无重力原地锁位，不改变姿态与位置，同时维持脚下地面扫描供退出路由使用。
	if (PairedState->IsInWallFinish())
	{
		OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
		OutProposedMove.bHasDirIntent = false;
		OutProposedMove.LinearVelocity = FVector::ZeroVector;
		OutProposedMove.AngularVelocityDegrees = FVector::ZeroVector;
		UpdateAirFloorBlackboard(Simulation, this, *StartingSyncState, *DefaultSimInputs, FVector::ZeroVector);
		return;
	}

	const FVector CurrentLocation = StartingSyncState->GetLocation_WorldSpace();
	const UE::PairedMovement::Private::FWallProbeResult WallProbe = ProbeTrackedWall_PhysicsThread(
		Simulation, CurrentLocation, PairedState->TravelDirection, *PairedState, TimeStep.ServerFrame, DeltaSeconds);

	UMoverBlackboard* SimBlackboard = Simulation->GetBlackboard_Mutable();
	if (SimBlackboard)
	{
		SimBlackboard->Set(UE::PairedMovement::Private::WallBlackboardKeys::LastWallProbe, WallProbe);
	}

	const FVector EffectiveWallNormal = !WallProbe.EffectiveWallNormal.IsNearlyZero()
		? WallProbe.EffectiveWallNormal
		: PairedState->WallNormal.GetSafeNormal();
	const FCharacterDefaultInputs* CharacterInputs = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
	const FVector ControlRightWorld = ComputeControlRightWorld(CharacterInputs);

	FVector NextDirection = PairedState->TravelDirection;
	FVector WallVelocity = FVector::ZeroVector;
	float UnusedNextSpeed = 0.0f;
	PairedMovementMath::ComputeWallControlledStep(
		PairedState->TravelDirection,
		PairedState->CurrentSpeed,
		EffectiveWallNormal,
		PairedState->WallState,
		MoveInputWorld,
		ControlRightWorld,
		PairedState->Params,
		DeltaSeconds,
		NextDirection,
		WallVelocity,
		UnusedNextSpeed);

	// 向下斜推贴墙触地时水平化方向，避免胶囊卡死钻地。
	FFloorCheckResult LastFloorResult;
	if (SimBlackboard && SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, LastFloorResult) && LastFloorResult.IsWalkableFloor())
	{
		const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(this);
		const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;
		if (LastFloorResult.FloorDist <= ExpectedFloorDist + 4.0f && NextDirection.Z < 0.0)
		{
			const FVector FlatTangent = NextDirection.GetSafeNormal2D();
			if (!FlatTangent.IsNearlyZero())
			{
				const double Speed = WallVelocity.Size();
				NextDirection = FlatTangent;
				WallVelocity = FlatTangent * Speed;
			}
		}
	}

	// 维护主导方外法线 Stand-off 距离（d_A = R + Clearance + |Offset.Y|），使被推方紧贴墙面无穿透且双方不重叠。
	FVector NormalCorrectionVel = FVector::ZeroVector;
	if (WallProbe.bHasWallContact && !EffectiveWallNormal.IsNearlyZero())
	{
		const float DesiredStandOff = PairedMovementMath::ComputeLeaderWallStandOffDistance(
			DefaultSimInputs->PawnCollisionRadius, PairedState->WallState, PairedState->Params.WallParams);
		const double DistError = static_cast<double>(DesiredStandOff) - WallProbe.WallDistance;
		if (FMath::Abs(DistError) > 1.5)
		{
			const double MaxCorrSpeed = static_cast<double>(FMath::Max(50.0f, PairedState->Params.WallParams.WallStandOffCorrectionSpeed));
			NormalCorrectionVel = EffectiveWallNormal * FMath::Clamp(DistError / static_cast<double>(DeltaSeconds), -MaxCorrSpeed, MaxCorrSpeed);
		}
	}

	const FVector TotalVelocity = ClampVelocityAgainstWorld_PhysicsThread(
		Simulation, CurrentLocation, WallVelocity + NormalCorrectionVel, DeltaSeconds);

	const FVector FacingHoriz = !NextDirection.GetSafeNormal2D().IsNearlyZero()
		? NextDirection.GetSafeNormal2D()
		: StartingSyncState->GetOrientation_WorldSpace().Vector().GetSafeNormal2D();
	const float TargetYaw = static_cast<float>(FacingHoriz.Rotation().Yaw);
	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetYaw,
		PairedState->Params.MaxTurnRateDegPerSec,
		DeltaSeconds,
		0.05f,
		PairedState->Params.TurnInterpSpeed);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.bHasDirIntent = true;
	OutProposedMove.DirectionIntent = NextDirection;
	OutProposedMove.LinearVelocity = TotalVelocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);

	// 刷新脚下地面扫描，供离墙切回 PairedMoveGround / PairedMoveAir 及会话退出判定使用。
	UpdateAirFloorBlackboard(Simulation, this, *StartingSyncState, *DefaultSimInputs, TotalVelocity * DeltaSeconds);
}

void UChaosPairedMoveWallMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FPairedMovementSyncState* PairedState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!StartingSyncState || !PairedState || PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(Params.TimeStep)
		|| !PairedState->IsOnWall())
	{
		return;
	}

	if (PairedState->IsInWallFinish())
	{
		// 终结悬停演出期内冻结 TravelDirection / CurrentSpeed / WallState / WallNormal，留待播完后甩飞 B。
		Super::SimulationTick_Implementation(Params, OutputState);
		return;
	}

	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		FVector EffectiveWallNormal = PairedState->WallNormal.GetSafeNormal();
		if (const UMoverBlackboard* SimBlackboard = Simulation ? Simulation->GetBlackboard() : nullptr)
		{
			UE::PairedMovement::Private::FWallProbeResult WallProbe;
			if (SimBlackboard->TryGet(UE::PairedMovement::Private::WallBlackboardKeys::LastWallProbe, WallProbe)
				&& WallProbe.SessionId == PairedState->SessionId
				&& WallProbe.ServerFrame == Params.TimeStep.ServerFrame)
			{
				if (WallProbe.bHasWallContact)
				{
					PairedState->WallLoseContactFrames = 0;
					if (!WallProbe.EffectiveWallNormal.IsNearlyZero())
					{
						EffectiveWallNormal = WallProbe.EffectiveWallNormal;
						PairedState->WallNormal = EffectiveWallNormal;
					}
				}
				else
				{
					++PairedState->WallLoseContactFrames;
				}
			}
		}

		const FCharacterDefaultInputs* CharacterInputs = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
		const FVector MoveInputWorld = CharacterInputs ? CharacterInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
		const FVector ControlRightWorld = ComputeControlRightWorld(CharacterInputs);

		FVector NextDirection = PairedState->TravelDirection;
		FVector UnusedVelocity = FVector::ZeroVector;
		float NextSpeed = PairedState->CurrentSpeed;
		PairedMovementMath::ComputeWallControlledStep(
			PairedState->TravelDirection,
			PairedState->CurrentSpeed,
			EffectiveWallNormal,
			PairedState->WallState,
			MoveInputWorld,
			ControlRightWorld,
			PairedState->Params,
			DeltaSeconds,
			NextDirection,
			UnusedVelocity,
			NextSpeed);

		if (const UMoverBlackboard* SimBlackboard = Simulation ? Simulation->GetBlackboard() : nullptr)
		{
			FFloorCheckResult LastFloorResult;
			if (SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, LastFloorResult) && LastFloorResult.IsWalkableFloor())
			{
				const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(this);
				const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;
				if (LastFloorResult.FloorDist <= ExpectedFloorDist + 4.0f && NextDirection.Z < 0.0)
				{
					const FVector FlatTangent = NextDirection.GetSafeNormal2D();
					if (!FlatTangent.IsNearlyZero())
					{
						NextDirection = FlatTangent;
					}
				}
			}
		}

		PairedState->TravelDirection = NextDirection;
		PairedState->CurrentSpeed = NextSpeed;
	}

	Super::SimulationTick_Implementation(Params, OutputState);

	// 贴墙期间自然达到 MaxDuration 时，在最后一物理帧末尾确定性晋升至 WallFinish 悬停演出期，零额外网络包零回滚。
	const bool bReachedActiveEnd = (PairedState->ExpirationServerFrame != INDEX_NONE && Params.TimeStep.ServerFrame != INDEX_NONE)
		? ((Params.TimeStep.ServerFrame + 1) >= PairedState->ExpirationServerFrame)
		: (PairedState->ExpirationSimTimeMs > 0.0 && (Params.TimeStep.BaseSimTimeMs + Params.TimeStep.StepMs) >= PairedState->ExpirationSimTimeMs);
	if (bReachedActiveEnd
		&& PairedState->Params.WallParams.bEnableWallFinish
		&& PairedState->Params.WallParams.WallFinishDurationSeconds > UE_SMALL_NUMBER)
	{
		const int32 FinishStartFrame = (Params.TimeStep.ServerFrame != INDEX_NONE)
			? (Params.TimeStep.ServerFrame + 1)
			: INDEX_NONE;
		const double FinishStartSimMs = Params.TimeStep.BaseSimTimeMs + Params.TimeStep.StepMs;
		if (PairedState->TryPromoteToWallFinish(
				FinishStartFrame,
				FinishStartSimMs,
				Params.TimeStep.StepMs,
				PairedState->Params.WallParams.WallFinishDurationSeconds))
		{
			if (FMoverDefaultSyncState* OutDefault = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
			{
				OutDefault->MoveDirectionIntent = FVector::ZeroVector;
				OutDefault->SetTransforms_WorldSpace(
					OutDefault->GetLocation_WorldSpace(),
					OutDefault->GetOrientation_WorldSpace(),
					FVector::ZeroVector,
					FVector::ZeroVector,
					/*MovementBase=*/nullptr,
					NAME_None);
			}
			UE_LOGF(LogPairedMovementModes, Log,
				"UChaosPairedMoveWallMode promoted to WallFinish on max duration. Frame=%d SessionId=%llu WallState=%u ExpFrame=%d FrozenSpeed=%.1f",
				Params.TimeStep.ServerFrame,
				PairedState->SessionId,
				static_cast<uint32>(PairedState->WallState),
				PairedState->ExpirationServerFrame,
				PairedState->CurrentSpeed);
		}
	}
}

UChaosPairedHoldMode::UChaosPairedHoldMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	MoveSource = nullptr;
	Transitions.Reset();

	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Leader);
	// 原地悬停锁位借用 UChaosCharacterAirExecutor 抵消重力，移除坠落/飞行标签防止 ABP 误切入 Falling。
	GameplayTags.RemoveTag(Mover_IsInAir);
	GameplayTags.RemoveTag(Mover_IsFlying);

	Transitions.Add(CreateDefaultSubobject<UChaosPairedMovementExitCheck>(TEXT("PairedHoldExitCheck")));
}

void UChaosPairedHoldMode::GenerateMove_Implementation(
	const FMoverSimContext& SimContext,
	const FMoverTickStartData& StartState,
	const FMoverTimeStep& TimeStep,
	FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	if (!Simulation)
	{
		return;
	}

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FPairedMovementSyncState* PairedState = StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || !StartingSyncState || !PairedState
		|| PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(TimeStep)
		|| DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FVector FacingHoriz = !PairedState->TravelDirection.GetSafeNormal2D().IsNearlyZero()
		? PairedState->TravelDirection.GetSafeNormal2D()
		: StartingSyncState->GetOrientation_WorldSpace().Vector().GetSafeNormal2D();
	const float TargetYaw = static_cast<float>(FacingHoriz.Rotation().Yaw);
	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetYaw,
		PairedState->Params.MaxTurnRateDegPerSec,
		DeltaSeconds,
		0.05f,
		PairedState->Params.TurnInterpSpeed);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.bHasDirIntent = false;
	OutProposedMove.LinearVelocity = FVector::ZeroVector;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);

	UpdateAirFloorBlackboard(Simulation, this, *StartingSyncState, *DefaultSimInputs, FVector::ZeroVector);
}

void UChaosPairedHoldMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FPairedMovementSyncState* PairedState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!StartingSyncState || !PairedState || PairedState->Role != EPairedMovementRole::Leader
		|| !PairedState->IsActive(Params.TimeStep))
	{
		return;
	}

	PairedState->CurrentSpeed = 0.0f;
	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosPairedFollowMode::UChaosPairedFollowMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	MoveSource = nullptr;
	Transitions.Reset();

	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Follower);
	// 跟随模式仅借用 UChaosCharacterAirExecutor 实现自由位姿耦合跟踪，不代表角色处于坠落态；
	// 移除父类 UChaosFlyingMode 附带的 Mover_IsInAir / Mover_IsFlying 标签，避免 ABP 状态机在蒙太奇混入/混出期间误切入 Falling。
	// 退出时仍由 UChaosPairedMovementExitCheck 根据 UpdateAirFloorBlackboard 实时地面扫描决定回落 Walking 或 Falling。
	GameplayTags.RemoveTag(Mover_IsInAir);
	GameplayTags.RemoveTag(Mover_IsFlying);

	Transitions.Add(CreateDefaultSubobject<UChaosPairedMovementExitCheck>(TEXT("PairedFollowExitCheck")));
}

void UChaosPairedFollowMode::GenerateMove_Implementation(
	const FMoverSimContext& SimContext,
	const FMoverTickStartData& StartState,
	const FMoverTimeStep& TimeStep,
	FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	if (!Simulation)
	{
		return;
	}

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
	const FMoverDefaultSyncState* StartingSyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FPairedMovementSyncState* PairedState = StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || !StartingSyncState || !PairedState
		|| PairedState->Role != EPairedMovementRole::Follower
		|| PairedState->SessionId == 0
		|| DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}
	const bool bSelfActive = PairedState->IsActive(TimeStep);
	if (!bSelfActive && PairedState->IsInWallFinish())
	{
		return;
	}

	// 首帧（StartServerFrame）尚无 PrevFrame 历史快照时，按帧末目标时刻（+1 步长）对确定性兜底锚点外推，
	// 使首帧 Follower 推进速度与 Leader 的 1 帧步进严格一致，且所有端完全确定。
	const double RawElapsedSec = (TimeStep.ServerFrame != INDEX_NONE && PairedState->StartServerFrame != INDEX_NONE)
		? static_cast<double>(FMath::Max(0, TimeStep.ServerFrame - PairedState->StartServerFrame) + 1) * static_cast<double>(DeltaSeconds)
		: ((TimeStep.BaseSimTimeMs - PairedState->StartSimTimeMs) * 0.001 + static_cast<double>(DeltaSeconds));
	const double FallbackElapsedSec = PairedState->bLeaderStationary ? 0.0 : FMath::Clamp(RawElapsedSec, 0.0, 0.25);
	FVector DesiredAnchor = PairedState->FallbackAnchorLocation + PairedState->FallbackAnchorVelocity * FallbackElapsedSec;
	float TargetFacingYaw = PairedState->FallbackFacingYaw;

	if (const UPairedMovementSimulation* PairedSim = Cast<UPairedMovementSimulation>(Simulation))
	{
		FVector LeaderLoc = FVector::ZeroVector;
		FVector LeaderVel = FVector::ZeroVector;
		FVector LeaderDir = FVector::ForwardVector;
		EPairedWallState LeaderWallState = EPairedWallState::None;
		FVector LeaderWallNormal = FVector::ZeroVector;
		bool bLeaderTickedThisFrame = false;
		EPairedMovementPhase LeaderPhase = EPairedMovementPhase::Active;
		bool bLeaderSnapshotStationary = false;
		if (PairedSim->TryGetLeaderState_PhysicsThread(
				PairedState->SessionId,
				TimeStep.ServerFrame,
				LeaderLoc,
				LeaderVel,
				LeaderDir,
				LeaderWallState,
				LeaderWallNormal,
				bLeaderTickedThisFrame,
				/*OutSpeed=*/nullptr,
				&LeaderPhase,
				/*OutExpirationServerFrame=*/nullptr,
				&bLeaderSnapshotStationary))
		{
			const bool bLeaderStationary = PairedState->bLeaderStationary
				|| bLeaderSnapshotStationary
				|| PairedState->IsInWallFinish()
				|| (LeaderPhase == EPairedMovementPhase::WallFinish);
			FVector LeaderEndLoc = LeaderLoc;
			PairedMovementMath::ComputeFollowerAnchor(
				LeaderLoc,
				LeaderVel,
				LeaderDir,
				bLeaderTickedThisFrame,
				LeaderWallState,
				PairedState->Params,
				DeltaSeconds,
				LeaderEndLoc,
				DesiredAnchor,
				TargetFacingYaw,
				bLeaderStationary);
			DesiredAnchor = ClampAnchorAgainstWorld_PhysicsThread(Simulation, LeaderEndLoc, DesiredAnchor);
		}
	}

	const FVector CurrentLocation = StartingSyncState->GetLocation_WorldSpace();
	const float MaxSpeed = FMath::Max3(100.0f, PairedState->Params.FollowerMaxTrackingSpeed, PairedMovementMath::ResolveMaxPossibleSpeed(PairedState->Params) * 1.6f);
	const FVector RawTrackingVelocity = ((DesiredAnchor - CurrentLocation) / DeltaSeconds).GetClampedToMaxSize(MaxSpeed);
	const FVector TrackingVelocity = ClampVelocityAgainstWorld_PhysicsThread(Simulation, CurrentLocation, RawTrackingVelocity, DeltaSeconds);

	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetFacingYaw,
		PairedState->Params.FollowerTurnRateDegPerSec,
		DeltaSeconds,
		0.05f,
		PairedState->Params.FollowerTurnInterpSpeed);

	OutProposedMove.MixMode = EMoveMixMode::OverrideAll;
	OutProposedMove.bHasDirIntent = !TrackingVelocity.IsNearlyZero();
	OutProposedMove.DirectionIntent = TrackingVelocity.GetSafeNormal2D();
	OutProposedMove.LinearVelocity = TrackingVelocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);

	// 保持更新黑板地面结果，以便退出协同模式时按接地状态切回 Walking 或 Falling。
	UpdateAirFloorBlackboard(Simulation, this, *StartingSyncState, *DefaultSimInputs, TrackingVelocity * DeltaSeconds);
}

void UChaosPairedFollowMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FPairedMovementSyncState* PairedState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FPairedMovementSyncState>();
	if (!PairedState || PairedState->Role != EPairedMovementRole::Follower || PairedState->SessionId == 0)
	{
		return;
	}
	const bool bFollowerInitiallyActive = PairedState->IsActive(Params.TimeStep);
	if (!bFollowerInitiallyActive && PairedState->IsInWallFinish())
	{
		return;
	}

	// 将主导方上一完整物理帧的确定性运动状态镜像写入跟随方同步态，确保无论何种方式结束会话时，
	// 跟随方（B）都掌握准确的最后推进方向、瞬时速度、贴墙状态与墙面外法线以计算飞出速度。
	if (const UPairedMovementSimulation* PairedSim = Cast<UPairedMovementSimulation>(Simulation))
	{
		FVector LeaderLoc = FVector::ZeroVector;
		FVector LeaderVel = FVector::ZeroVector;
		FVector LeaderDir = FVector::ForwardVector;
		EPairedWallState LeaderWallState = EPairedWallState::None;
		FVector LeaderWallNormal = FVector::ZeroVector;
		bool bLeaderTickedThisFrame = false;
		float LeaderSpeed = 0.0f;
		EPairedMovementPhase LeaderPhase = EPairedMovementPhase::Active;
		int32 LeaderExpirationFrame = INDEX_NONE;
		bool bLeaderSnapshotStationary = false;
		if (PairedSim->TryGetLeaderState_PhysicsThread(
				PairedState->SessionId,
				Params.TimeStep.ServerFrame,
				LeaderLoc,
				LeaderVel,
				LeaderDir,
				LeaderWallState,
				LeaderWallNormal,
				bLeaderTickedThisFrame,
				&LeaderSpeed,
				&LeaderPhase,
				&LeaderExpirationFrame,
				&bLeaderSnapshotStationary))
		{
			if (bLeaderSnapshotStationary)
			{
				PairedState->bLeaderStationary = true;
			}
			if (!PairedState->IsInWallFinish())
			{
				PairedState->WallState = LeaderWallState;
				PairedState->WallNormal = LeaderWallNormal;
				if (!LeaderDir.IsNearlyZero())
				{
					PairedState->TravelDirection = LeaderDir;
				}
				PairedState->CurrentSpeed = PairedState->bLeaderStationary
					? 0.0f
					: ((LeaderSpeed > UE_SMALL_NUMBER) ? LeaderSpeed : static_cast<float>(LeaderVel.Size()));
			}

			if (LeaderPhase == EPairedMovementPhase::WallFinish && !PairedState->IsInWallFinish())
			{
				const int32 SyncFinishStart = Params.TimeStep.ServerFrame;
				const float EffectiveDuration = PairedState->Params.WallParams.WallFinishDurationSeconds;
				if (PairedState->TryPromoteToWallFinish(SyncFinishStart, Params.TimeStep.BaseSimTimeMs, Params.TimeStep.StepMs, EffectiveDuration))
				{
					if (LeaderExpirationFrame != INDEX_NONE)
					{
						PairedState->ExpirationServerFrame = LeaderExpirationFrame;
					}
				}
			}
		}
	}

	if (!PairedState->IsActive(Params.TimeStep))
	{
		return;
	}

	Super::SimulationTick_Implementation(Params, OutputState);

	// 与主导方同帧对齐：贴墙自然超时最后一物理帧末尾同步晋升至 WallFinish，避免 B 提前 1 帧退出。
	if (!PairedState->IsInWallFinish()
		&& PairedState->IsOnWall()
		&& PairedState->Params.WallParams.bEnableWallFinish
		&& PairedState->Params.WallParams.WallFinishDurationSeconds > UE_SMALL_NUMBER)
	{
		const bool bReachedActiveEnd = (PairedState->ExpirationServerFrame != INDEX_NONE && Params.TimeStep.ServerFrame != INDEX_NONE)
			? ((Params.TimeStep.ServerFrame + 1) >= PairedState->ExpirationServerFrame)
			: (PairedState->ExpirationSimTimeMs > 0.0 && (Params.TimeStep.BaseSimTimeMs + Params.TimeStep.StepMs) >= PairedState->ExpirationSimTimeMs);
		if (bReachedActiveEnd)
		{
			const int32 FinishStartFrame = (Params.TimeStep.ServerFrame != INDEX_NONE)
				? (Params.TimeStep.ServerFrame + 1)
				: INDEX_NONE;
			const double FinishStartSimMs = Params.TimeStep.BaseSimTimeMs + Params.TimeStep.StepMs;
			if (PairedState->TryPromoteToWallFinish(
					FinishStartFrame,
					FinishStartSimMs,
					Params.TimeStep.StepMs,
					PairedState->Params.WallParams.WallFinishDurationSeconds))
			{
				if (FMoverDefaultSyncState* OutDefault = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>())
				{
					OutDefault->MoveDirectionIntent = FVector::ZeroVector;
					OutDefault->SetTransforms_WorldSpace(
						OutDefault->GetLocation_WorldSpace(),
						OutDefault->GetOrientation_WorldSpace(),
						FVector::ZeroVector,
						FVector::ZeroVector,
						/*MovementBase=*/nullptr,
						NAME_None);
				}
			}
		}
	}
}
