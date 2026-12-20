#include "MoverMode/WallDrag/ChaosWallDragCarryMode.h"

#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoverDataModelTypes.h"
#include "MoverLayeredMove/YanWallGrindMove.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "Physics/GenericPhysicsInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosWallDragCarryMode)

namespace
{
	FVector ClampCarryVelocityAgainstWorld_PhysicsThread(
		const UChaosMoverSimulation* Simulation,
		const FVector&               StartLocation,
		const FVector&               DesiredVelocity,
		const float                  DeltaSeconds)
	{
		if (!Simulation || DeltaSeconds <= UE_SMALL_NUMBER || DesiredVelocity.IsNearlyZero())
		{
			return DesiredVelocity;
		}

		const FChaosMoverSimulationDefaultInputs* SimInputs =
		Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>();
		if (!SimInputs || !SimInputs->World)
		{
			return DesiredVelocity;
		}

		const FVector StepDelta = DesiredVelocity * static_cast<double>(DeltaSeconds);
		const double  StepDist  = StepDelta.Size();
		if (StepDist <= UE_KINDA_SMALL_NUMBER)
		{
			return DesiredVelocity;
		}

		// 在物理线程对静态墙体与可破坏物执行安全球扫，消除入墙法向分量，防止高速抓持在调度延迟窗口内穿墙。
		constexpr float ClearanceCm = 4.0f;
		const float     ProbeRadius = FMath::Max(SimInputs->PawnCollisionRadius, 18.0f);
		const FVector   StepDir     = StepDelta / StepDist;
		const FVector   SweepEnd    = StartLocation + StepDir * (StepDist + static_cast<double>(ClearanceCm));

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_Destructible);

		TArray<FHitResult> Hits;
		if (!Chaos::Private::FGenericPhysicsInterface_Internal::SpherecastMulti(SimInputs->World,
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
				// 贴地平飞时仅消除向下入地分量，不注入向上回弹速度；墙体接触保持适度脱穿。
				const double DepenSpeed = (HitNormal.Z > 0.65)
					                          ? 0.0
					                          : FMath::Clamp(static_cast<double>(Hit.PenetrationDepth) / static_cast<double>(DeltaSeconds), 0.0, 250.0);
				ClampedVelocity = (ClampedVelocity - HitNormal * NormalSpeed) + HitNormal * DepenSpeed;
			}
			else
			{
				const double SafeApproach     = FMath::Max(0.0, static_cast<double>(Hit.Distance) - static_cast<double>(ClearanceCm));
				const double MaxIntoWallSpeed = SafeApproach / static_cast<double>(DeltaSeconds);
				if (-NormalSpeed > MaxIntoWallSpeed)
				{
					ClampedVelocity -= HitNormal * (NormalSpeed + MaxIntoWallSpeed);
				}
			}
		}

		return ClampedVelocity;
	}

	FName ResolveCarryExitModeName(const FMoverSyncState& SyncState, const FName FallbackExitMode)
	{
		for (const TSharedPtr<FLayeredMoveBase>& Move : SyncState.LayeredMoves.GetActiveMoves())
		{
			if (Move && Move->GetScriptStruct() == FYanLayeredMove_WallGrind::StaticStruct())
			{
				const FYanLayeredMove_WallGrind& GrindMove = static_cast<const FYanLayeredMove_WallGrind&>(*Move);
				if (!GrindMove.bSessionEnded && !GrindMove.PreferredGrindMode.IsNone())
				{
					return GrindMove.PreferredGrindMode;
				}
			}
		}
		return FallbackExitMode;
	}
}

const FName UChaosWallDragCarryMode::ModeName(TEXT("WallDragCarry"));
const FName UChaosWallDragCarriedMode::ModeName(TEXT("WallDragCarried"));

UChaosWallDragCarryMode::UChaosWallDragCarryMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsWallDragCarrying);
}

FVector UChaosWallDragCarryMode::ComputeSteeredCarryDirection(const FVector& InitialDirection, const FVector& CurrentDirection, const FVector& MoveInputWorld, const FRotator& ControlRotation, const FWallDragCarryParams& Params, const float DeltaSeconds)
{
	const FVector InitHoriz = InitialDirection.GetSafeNormal2D().IsNearlyZero()
		                          ? FVector::ForwardVector
		                          : InitialDirection.GetSafeNormal2D();
	const FVector SafeCurrent = CurrentDirection.GetSafeNormal().IsNearlyZero()
		                            ? InitHoriz
		                            : CurrentDirection.GetSafeNormal();
	const FVector CurHoriz = SafeCurrent.GetSafeNormal2D().IsNearlyZero()
		                         ? InitHoriz
		                         : SafeCurrent.GetSafeNormal2D();

	if (DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return SafeCurrent;
	}

	const float AirControl        = FMath::Clamp(Params.CarryAirControlRatio, 0.0f, 1.0f);
	const float MaxTurnRate       = FMath::Max(1.0f, Params.MaxCarryTurnRateDegPerSec);
	const float MaxStepTurnDeg    = MaxTurnRate * DeltaSeconds;
	const float MaxTotalYawOffset = FMath::Clamp(Params.MaxTotalSteerAngleDegrees, 0.0f, 175.0f);
	const float MaxPitchDeg       = FMath::Clamp(Params.MaxPitchDegrees, 0.0f, 80.0f);

	const float InitYaw = InitHoriz.Rotation().Yaw;
	const float CurYaw  = CurHoriz.Rotation().Yaw;

	// 仅取当前航向右侧分量：允许左右拐向墙面，彻底屏蔽反向刹车与瞬间掉头
	const FVector RightDir     = FVector::CrossProduct(FVector::UpVector, CurHoriz).GetSafeNormal();
	const float   LateralInput = !MoveInputWorld.IsNearlyZero()
		                           ? static_cast<float>(FMath::Clamp(FVector::DotProduct(MoveInputWorld, RightDir), -1.0, 1.0))
		                           : 0.0f;

	const float DesiredYawDelta  = FMath::Clamp(LateralInput * AirControl * MaxTurnRate * DeltaSeconds, -MaxStepTurnDeg, MaxStepTurnDeg);
	const float CurrentYawOffset = FRotator::NormalizeAxis(CurYaw - InitYaw);
	const float NextYawOffset    = FMath::Clamp(CurrentYawOffset + DesiredYawDelta, -MaxTotalYawOffset, MaxTotalYawOffset);
	const float NextYaw          = FRotator::NormalizeAxis(InitYaw + NextYawOffset);

	// 俯仰角以受限速率跟随玩家控制视角俯仰，允许将目标压向地面或抬向高墙
	const float CurPitch     = FRotator::NormalizeAxis(SafeCurrent.Rotation().Pitch);
	const float DesiredPitch = FMath::Clamp(FRotator::NormalizeAxis(ControlRotation.Pitch), -MaxPitchDeg, MaxPitchDeg);
	const float MaxPitchStep = FMath::Max(1.0f, AirControl * MaxTurnRate) * DeltaSeconds;
	const float NextPitch    = FMath::Clamp(CurPitch + FMath::Clamp(DesiredPitch - CurPitch, -MaxPitchStep, MaxPitchStep),
	                                     -MaxPitchDeg,
	                                     MaxPitchDeg);

	const FVector Result = FRotator(NextPitch, NextYaw, 0.0f).Vector().GetSafeNormal();
	return Result.IsNearlyZero() ? SafeCurrent : Result;
}

void UChaosWallDragCarryMode::GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	const FMoverDefaultSyncState*  DefaultSync  = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FWallDragCarrySyncState* CarryState   = StartState.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
	const float                    DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSync || !CarryState || CarryState->Role != EWallDragCarryRole::Attacker
	    || !CarryState->IsActive(TimeStep.BaseSimTimeMs) || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FCharacterDefaultInputs* CharInputs      = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	const FVector                  MoveInputWorld  = CharInputs ? CharInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
	const FRotator                 ControlRotation = CharInputs ? CharInputs->ControlRotation : DefaultSync->GetOrientation_WorldSpace();

	const FVector SteeredDir = ComputeSteeredCarryDirection(CarryState->InitialDirection,
	                                                        CarryState->CurrentDirection,
	                                                        MoveInputWorld,
	                                                        ControlRotation,
	                                                        CarryState->Params,
	                                                        DeltaSeconds);

	FVector Velocity = SteeredDir * CarryState->Params.CarrySpeed;
	if (CarryState->Params.CarryGravityScale > 0.0f)
	{
		// 贴近可站立地面且未向下俯冲时跳过微重力下压，避免持续压地导致物理步产生正向弹起速度漂移。
		bool bSupportedOnWalkableFloor = false;
		if (SteeredDir.Z >= -0.02)
		{
			if (const UMoverBlackboard* Blackboard = Simulation ? Simulation->GetBlackboard() : nullptr)
			{
				FFloorCheckResult FloorResult;
				if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
				{
					const IChaosCharacterFloorInterface* FloorInterface    = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(this);
					const float                          ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 90.0f;
					bSupportedOnWalkableFloor                              = (FloorResult.FloorDist <= ExpectedFloorDist + 4.0f);
				}
			}
		}

		if (!bSupportedOnWalkableFloor)
		{
			const FChaosMoverSimulationDefaultInputs* SimInputs = Simulation
				                                                      ? Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>()
				                                                      : nullptr;
			const FVector GravityDir       = SimInputs ? -SimInputs->UpDir : FVector::DownVector;
			const double  GravityMagnitude = (SimInputs && !SimInputs->Gravity.IsNearlyZero()) ? SimInputs->Gravity.Size() : 980.0;
			const double  ElapsedSeconds   = FMath::Max(0.0, (TimeStep.BaseSimTimeMs - CarryState->StartSimTimeMs) * 0.001);
			const double  GravityDropSpeed = FMath::Min(
				GravityMagnitude * static_cast<double>(CarryState->Params.CarryGravityScale) * ElapsedSeconds,
				static_cast<double>(CarryState->Params.CarrySpeed) * 0.45);
			Velocity += GravityDir * GravityDropSpeed;
		}
	}

	Velocity = ClampCarryVelocityAgainstWorld_PhysicsThread(Simulation, DefaultSync->GetLocation_WorldSpace(), Velocity, DeltaSeconds);

	const float TargetYaw = SteeredDir.GetSafeNormal2D().IsNearlyZero()
		                        ? DefaultSync->GetOrientation_WorldSpace().Yaw
		                        : SteeredDir.GetSafeNormal2D().Rotation().Yaw;
	const float DeltaYaw    = FRotator::NormalizeAxis(TargetYaw - DefaultSync->GetOrientation_WorldSpace().Yaw);
	const float MaxTurnRate = FMath::Max(1.0f, CarryState->Params.MaxCarryTurnRateDegPerSec);
	const float YawRate     = FMath::Clamp(DeltaYaw / DeltaSeconds, -MaxTurnRate, MaxTurnRate);

	OutProposedMove.MixMode                = EMoveMixMode::OverrideAll;
	OutProposedMove.LinearVelocity         = Velocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);
}

void UChaosWallDragCarryMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FWallDragCarrySyncState*      CarryState  = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FWallDragCarrySyncState>();
	const FMoverDefaultSyncState* DefaultSync = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!DefaultSync || !CarryState || CarryState->Role != EWallDragCarryRole::Attacker
	    || !CarryState->IsActive(Params.TimeStep.BaseSimTimeMs))
	{
		if (CarryState)
		{
			CarryState->Clear();
			OutputState.SyncState.SyncStateCollection.RemoveDataByType(FWallDragCarrySyncState::StaticStruct());
		}
		OutputState.MovementEndState.NextModeName = ResolveCarryExitModeName(OutputState.SyncState, ExitMovementMode);
		OutputState.MovementEndState.RemainingMs  = Params.TimeStep.StepMs;
		return;
	}

	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (DeltaSeconds > UE_SMALL_NUMBER)
	{
		const FCharacterDefaultInputs* CharInputs      = Params.StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
		const FVector                  MoveInputWorld  = CharInputs ? CharInputs->GetMoveInput_WorldSpace() : FVector::ZeroVector;
		const FRotator                 ControlRotation = CharInputs ? CharInputs->ControlRotation : DefaultSync->GetOrientation_WorldSpace();
		CarryState->CurrentDirection                   = ComputeSteeredCarryDirection(CarryState->InitialDirection,
		                                                            CarryState->CurrentDirection,
		                                                            MoveInputWorld,
		                                                            ControlRotation,
		                                                            CarryState->Params,
		                                                            DeltaSeconds);
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosWallDragCarriedMode::UChaosWallDragCarriedMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsWallDragCarrying);
}

void UChaosWallDragCarriedMode::GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const
{
	OutProposedMove = FProposedMove();

	const FMoverDefaultSyncState*  DefaultSync  = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	const FWallDragCarrySyncState* CarryState   = StartState.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
	const float                    DeltaSeconds = TimeStep.StepMs * 0.001f;
	if (!DefaultSync || !CarryState || CarryState->Role != EWallDragCarryRole::Victim
	    || !CarryState->IsActive(TimeStep.BaseSimTimeMs) || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	const FVector DesiredAnchor       = CarryState->ComputeExtrapolatedAnchor(TimeStep.BaseSimTimeMs);
	const FVector CurrentLocation     = DefaultSync->GetLocation_WorldSpace();
	const float   MaxSpeed            = FMath::Max3(100.0f, CarryState->Params.VictimFollowMaxSpeed, CarryState->Params.CarrySpeed * 1.6f);
	const FVector RawTrackingVelocity = ((DesiredAnchor - CurrentLocation) / DeltaSeconds).GetClampedToMaxSize(MaxSpeed);
	const FVector TrackingVelocity    = ClampCarryVelocityAgainstWorld_PhysicsThread(Simulation, CurrentLocation, RawTrackingVelocity, DeltaSeconds);

	const float DeltaYaw    = FRotator::NormalizeAxis(CarryState->TargetFacingYaw - DefaultSync->GetOrientation_WorldSpace().Yaw);
	const float MaxTurnRate = FMath::Max(1.0f, CarryState->Params.VictimTurnRateDegrees);
	const float YawRate     = FMath::Clamp(DeltaYaw / DeltaSeconds, -MaxTurnRate, MaxTurnRate);

	OutProposedMove.MixMode                = EMoveMixMode::OverrideAll;
	OutProposedMove.LinearVelocity         = TrackingVelocity;
	OutProposedMove.AngularVelocityDegrees = FVector(0.0, 0.0, YawRate);
}

void UChaosWallDragCarriedMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	FWallDragCarrySyncState* CarryState = OutputState.SyncState.SyncStateCollection.FindMutableDataByType<FWallDragCarrySyncState>();
	if (!CarryState || CarryState->Role != EWallDragCarryRole::Victim
	    || !CarryState->IsActive(Params.TimeStep.BaseSimTimeMs))
	{
		if (CarryState)
		{
			CarryState->Clear();
			OutputState.SyncState.SyncStateCollection.RemoveDataByType(FWallDragCarrySyncState::StaticStruct());
		}
		OutputState.MovementEndState.NextModeName = ResolveCarryExitModeName(OutputState.SyncState, ExitMovementMode);
		OutputState.MovementEndState.RemainingMs  = Params.TimeStep.StepMs;
		return;
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosWallDragCarryEnterCheck::UChaosWallDragCarryEnterCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UChaosWallDragCarryEnterCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FWallDragCarrySyncState* CarryState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FWallDragCarrySyncState>();
	if (CarryState && CarryState->IsActive(Params.TimeStep.BaseSimTimeMs))
	{
		const FName TargetMode = (CarryState->Role == EWallDragCarryRole::Attacker) ? AttackerCarryModeName : VictimCarriedModeName;
		if (TargetMode.IsNone() || Params.StartState.SyncState.MovementMode == TargetMode)
		{
			return FTransitionEvalResult::NoTransition;
		}
		return FTransitionEvalResult(TargetMode);
	}

	// 贴面摩擦（墙面/斜墙/地面）活跃期间始终维持其期望模式（如 Falling），
	// 配合 FYanLayeredMove_WallGrind 暴露的 Mover.DisableLanding，彻底避免被 Walking 地面约束抢占。
	if (!FContextualSceneMovementState::IsInSceneMode(Params.StartState.SyncState))
	{
		for (const TSharedPtr<FLayeredMoveBase>& Move : Params.StartState.SyncState.LayeredMoves.GetActiveMoves())
		{
			if (Move && Move->GetScriptStruct() == FYanLayeredMove_WallGrind::StaticStruct())
			{
				const FYanLayeredMove_WallGrind& GrindMove = static_cast<const FYanLayeredMove_WallGrind&>(*Move);
				const bool                       bStarted  = (GrindMove.ServerStepMs <= 0.0) || (Params.TimeStep.ServerFrame >= GrindMove.StartFrame);
				if (!GrindMove.bSessionEnded && bStarted && !GrindMove.PreferredGrindMode.IsNone()
				    && Params.StartState.SyncState.MovementMode != GrindMove.PreferredGrindMode)
				{
					return FTransitionEvalResult(GrindMove.PreferredGrindMode);
				}
			}
		}
	}

	return FTransitionEvalResult::NoTransition;
}
