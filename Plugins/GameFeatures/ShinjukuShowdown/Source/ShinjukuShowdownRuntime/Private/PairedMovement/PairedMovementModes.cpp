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
#include "Physics/GenericPhysicsInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PairedMovementModes)

DEFINE_LOG_CATEGORY_STATIC(LogPairedMovementModes, Log, All);

namespace
{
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
const FName UChaosPairedFollowMode::ModeName(TEXT("PairedFollow"));

UChaosPairedMoveGroundMode::UChaosPairedMoveGroundMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	// 清空父类自带的 WalkingSource 与默认 FallingCheck，改由本模式直接生成速度并管理地空/退出转换。
	MoveSource = nullptr;
	Transitions.Reset();

	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement);
	GameplayTags.AddTag(PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Leader);

	Transitions.Add(CreateDefaultSubobject<UChaosPairedMovementExitCheck>(TEXT("PairedGroundExitCheck")));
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
	PairedMovementMath::ComputeControlledHorizontalStep(
		PairedState->TravelDirection,
		MoveInputWorld,
		PairedState->Params,
		DeltaSeconds,
		NextDirection,
		HorizontalVelocity);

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
		DeltaSeconds);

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
		PairedMovementMath::ComputeControlledHorizontalStep(
			PairedState->TravelDirection,
			MoveInputWorld,
			PairedState->Params,
			DeltaSeconds,
			NextDirection,
			UnusedVelocity);
		PairedState->TravelDirection = NextDirection;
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
	PairedMovementMath::ComputeControlledHorizontalStep(
		PairedState->TravelDirection,
		MoveInputWorld,
		PairedState->Params,
		DeltaSeconds,
		NextDirection,
		HorizontalVelocity);

	// 空中无重力水平推进，同时对墙体/障碍执行安全速度钳制，避免高速穿墙。
	HorizontalVelocity = ClampVelocityAgainstWorld_PhysicsThread(
		Simulation, StartingSyncState->GetLocation_WorldSpace(), HorizontalVelocity, DeltaSeconds);

	const float TargetYaw = static_cast<float>(NextDirection.Rotation().Yaw);
	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetYaw,
		PairedState->Params.MaxTurnRateDegPerSec,
		DeltaSeconds);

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
		PairedMovementMath::ComputeControlledHorizontalStep(
			PairedState->TravelDirection,
			MoveInputWorld,
			PairedState->Params,
			DeltaSeconds,
			NextDirection,
			UnusedVelocity);
		PairedState->TravelDirection = NextDirection;
	}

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
		|| !PairedState->IsActive(TimeStep)
		|| DeltaSeconds <= UE_SMALL_NUMBER)
	{
		return;
	}

	// 首帧（StartServerFrame）尚无 PrevFrame 历史快照时，按帧末目标时刻（+1 步长）对确定性兜底锚点外推，
	// 使首帧 Follower 推进速度与 Leader 的 1 帧步进严格一致，且所有端完全确定。
	const double RawElapsedSec = (TimeStep.ServerFrame != INDEX_NONE && PairedState->StartServerFrame != INDEX_NONE)
		? static_cast<double>(FMath::Max(0, TimeStep.ServerFrame - PairedState->StartServerFrame) + 1) * static_cast<double>(DeltaSeconds)
		: ((TimeStep.BaseSimTimeMs - PairedState->StartSimTimeMs) * 0.001 + static_cast<double>(DeltaSeconds));
	const double FallbackElapsedSec = FMath::Clamp(RawElapsedSec, 0.0, 0.25);
	FVector DesiredAnchor = PairedState->FallbackAnchorLocation + PairedState->FallbackAnchorVelocity * FallbackElapsedSec;
	float TargetFacingYaw = PairedState->FallbackFacingYaw;

	if (const UPairedMovementSimulation* PairedSim = Cast<UPairedMovementSimulation>(Simulation))
	{
		FVector LeaderLoc = FVector::ZeroVector;
		FVector LeaderVel = FVector::ZeroVector;
		FVector LeaderDir = FVector::ForwardVector;
		bool bLeaderTickedThisFrame = false;
		if (PairedSim->TryGetLeaderState_PhysicsThread(
				PairedState->SessionId,
				TimeStep.ServerFrame,
				LeaderLoc,
				LeaderVel,
				LeaderDir,
				bLeaderTickedThisFrame))
		{
			FVector LeaderEndLoc = LeaderLoc;
			PairedMovementMath::ComputeFollowerAnchor(
				LeaderLoc,
				LeaderVel,
				LeaderDir,
				bLeaderTickedThisFrame,
				PairedState->Params,
				DeltaSeconds,
				LeaderEndLoc,
				DesiredAnchor,
				TargetFacingYaw);
			DesiredAnchor = ClampAnchorAgainstWorld_PhysicsThread(Simulation, LeaderEndLoc, DesiredAnchor);
		}
	}

	const FVector CurrentLocation = StartingSyncState->GetLocation_WorldSpace();
	const float MaxSpeed = FMath::Max3(100.0f, PairedState->Params.FollowerMaxTrackingSpeed, PairedState->Params.ForwardSpeed * 1.6f);
	const FVector RawTrackingVelocity = ((DesiredAnchor - CurrentLocation) / DeltaSeconds).GetClampedToMaxSize(MaxSpeed);
	const FVector TrackingVelocity = ClampVelocityAgainstWorld_PhysicsThread(Simulation, CurrentLocation, RawTrackingVelocity, DeltaSeconds);

	const float YawRate = PairedMovementMath::ComputeYawRateDegrees(
		StartingSyncState->GetOrientation_WorldSpace().Yaw,
		TargetFacingYaw,
		PairedState->Params.FollowerTurnRateDegPerSec,
		DeltaSeconds);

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
	const FPairedMovementSyncState* PairedState = OutputState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || PairedState->Role != EPairedMovementRole::Follower
		|| !PairedState->IsActive(Params.TimeStep))
	{
		return;
	}

	Super::SimulationTick_Implementation(Params, OutputState);
}

UChaosPairedMovementEnterCheck::UChaosPairedMovementEnterCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FName UChaosPairedMovementEnterCheck::ResolveTargetModeName(
	const FPairedMovementSyncState& PairedState,
	const FName CurrentModeName,
	const bool bIsGrounded)
{
	const FName GroundMode = !PairedState.GroundModeName.IsNone()
		? PairedState.GroundModeName
		: ((PairedState.Role == EPairedMovementRole::Follower) ? UChaosPairedFollowMode::ModeName : UChaosPairedMoveGroundMode::ModeName);
	const FName AirMode = !PairedState.AirModeName.IsNone()
		? PairedState.AirModeName
		: ((PairedState.Role == EPairedMovementRole::Follower) ? UChaosPairedFollowMode::ModeName : UChaosPairedMoveAirMode::ModeName);

	if (CurrentModeName == GroundMode || CurrentModeName == AirMode)
	{
		return NAME_None;
	}

	return bIsGrounded ? GroundMode : AirMode;
}

FTransitionEvalResult UChaosPairedMovementEnterCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep))
	{
		return FTransitionEvalResult::NoTransition;
	}

	bool bIsGrounded = false;
	if (Simulation)
	{
		if (const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin())
		{
			bIsGrounded = CurrentMode->HasGameplayTag(Mover_IsOnGround, true);
		}
		if (!bIsGrounded)
		{
			if (const UMoverBlackboard* Blackboard = Simulation->GetBlackboard())
			{
				FFloorCheckResult FloorResult;
				if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
				{
					bIsGrounded = true;
				}
			}
		}
	}

	const FName TargetMode = ResolveTargetModeName(*PairedState, Params.StartState.SyncState.MovementMode, bIsGrounded);
	if (TargetMode.IsNone())
	{
		return FTransitionEvalResult::NoTransition;
	}

	if (Simulation && !Simulation->HasMovementMode(TargetMode))
	{
		UE_LOGF(LogPairedMovementModes, Warning,
			"UChaosPairedMovementEnterCheck target mode '%ls' is not registered on MoverComponent.",
			*TargetMode.ToString());
		return FTransitionEvalResult::NoTransition;
	}

	return FTransitionEvalResult(TargetMode);
}

UChaosPairedGroundToAirCheck::UChaosPairedGroundToAirCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	SharedSettingsClasses.Add(USharedChaosCharacterMovementSettings::StaticClass());
}

void UChaosPairedGroundToAirCheck::OnRegistered()
{
	Super::OnRegistered();
	if (UMoverComponent* MoverComp = GetMoverComponent())
	{
		if (TObjectPtr<const USharedChaosCharacterMovementSettings> SharedSettings = MoverComp->FindSharedSettings<USharedChaosCharacterMovementSettings>())
		{
			SharedSettingsWeakPtr = SharedSettings.Get();
		}
	}
}

bool UChaosPairedGroundToAirCheck::ShouldTransitionToAir(
	const bool bHasWalkableFloor,
	const float FloorDist,
	const float ExpectedFloorDistance,
	const float MaxStepHeight)
{
	if (!bHasWalkableFloor)
	{
		return true;
	}
	return (FloorDist - ExpectedFloorDistance) > MaxStepHeight;
}

FTransitionEvalResult UChaosPairedGroundToAirCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (!Simulation)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FName AirModeName = !PairedState->AirModeName.IsNone() ? PairedState->AirModeName : UChaosPairedMoveAirMode::ModeName;
	if (AirModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(AirModeName))
	{
		return FTransitionEvalResult::NoTransition;
	}

	UMoverBlackboard* Blackboard = Simulation->GetBlackboard_Mutable();
	if (!Blackboard)
	{
		return FTransitionEvalResult::NoTransition;
	}

	FFloorCheckResult FloorResult;
	const bool bHasFloorEntry = Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult);
	if (!bHasFloorEntry)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
	const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
	const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;

	const TStrongObjectPtr<const USharedChaosCharacterMovementSettings> SharedSettings = SharedSettingsWeakPtr.Pin();
	const float MaxStepHeight = SharedSettings ? SharedSettings->MaxStepHeight : 45.0f;

	const bool bUnsupported = ShouldTransitionToAir(FloorResult.IsWalkableFloor(), FloorResult.FloorDist, ExpectedFloorDist, MaxStepHeight);
	if (!bUnsupported)
	{
		Blackboard->Set(CommonBlackboard::TimeSinceSupported, 0.0f);
		return FTransitionEvalResult::NoTransition;
	}

	float TimeSinceSupported = 0.0f;
	Blackboard->TryGet(CommonBlackboard::TimeSinceSupported, TimeSinceSupported);
	TimeSinceSupported += Params.TimeStep.StepMs * 0.001f;
	Blackboard->Set(CommonBlackboard::TimeSinceSupported, TimeSinceSupported);

	if (TimeSinceSupported >= MaxUnsupportedTimeSeconds)
	{
		return FTransitionEvalResult(AirModeName);
	}

	return FTransitionEvalResult::NoTransition;
}

UChaosPairedAirToGroundCheck::UChaosPairedAirToGroundCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	bFirstSubStepOnly = true;
}

bool UChaosPairedAirToGroundCheck::ShouldTransitionToGround(
	const bool bHasWalkableFloor,
	const float FloorDist,
	const float ExpectedFloorDistance,
	const float DistanceTolerance)
{
	if (!bHasWalkableFloor)
	{
		return false;
	}
	return FloorDist <= (ExpectedFloorDistance + DistanceTolerance + UE_KINDA_SMALL_NUMBER);
}

FTransitionEvalResult UChaosPairedAirToGroundCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (!Simulation)
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (!PairedState || !PairedState->IsActive(Params.TimeStep))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const FName GroundModeName = !PairedState->GroundModeName.IsNone() ? PairedState->GroundModeName : UChaosPairedMoveGroundMode::ModeName;
	if (GroundModeName == Params.StartState.SyncState.MovementMode || !Simulation->HasMovementMode(GroundModeName))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const UMoverBlackboard* Blackboard = Simulation->GetBlackboard();
	FFloorCheckResult FloorResult;
	if (!Blackboard || !Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult))
	{
		return FTransitionEvalResult::NoTransition;
	}

	const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
	const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
	const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;

	if (ShouldTransitionToGround(FloorResult.IsWalkableFloor(), FloorResult.FloorDist, ExpectedFloorDist, LandingDistanceTolerance))
	{
		return FTransitionEvalResult(GroundModeName);
	}

	return FTransitionEvalResult::NoTransition;
}

UChaosPairedMovementExitCheck::UChaosPairedMovementExitCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FName UChaosPairedMovementExitCheck::ResolveExitModeName(const FPairedMovementSyncState* PairedState, const bool bHasWalkableFloor)
{
	if (PairedState && !PairedState->ExitModeName.IsNone())
	{
		return PairedState->ExitModeName;
	}
	return bHasWalkableFloor ? DefaultModeNames::Walking : DefaultModeNames::Falling;
}

FTransitionEvalResult UChaosPairedMovementExitCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (PairedState && PairedState->IsActive(Params.TimeStep))
	{
		return FTransitionEvalResult::NoTransition;
	}

	bool bHasWalkableFloor = false;
	if (Simulation)
	{
		if (const UMoverBlackboard* Blackboard = Simulation->GetBlackboard())
		{
			FFloorCheckResult FloorResult;
			if (Blackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult) && FloorResult.IsWalkableFloor())
			{
				const TStrongObjectPtr<const UBaseMovementMode> CurrentMode = Simulation->FindMovementModeByName(Params.StartState.SyncState.MovementMode).Pin();
				const IChaosCharacterFloorInterface* FloorInterface = UE::ChaosMover::GetModeInterface<const IChaosCharacterFloorInterface>(CurrentMode.Get());
				const float ExpectedFloorDist = FloorInterface ? FloorInterface->GetExpectedFloorDistance() : 95.0f;
				bHasWalkableFloor = (FloorResult.FloorDist <= ExpectedFloorDist + 16.0f);
			}
		}
	}

	const FName ExitMode = ResolveExitModeName(PairedState, bHasWalkableFloor);
	return FTransitionEvalResult(ExitMode);
}

void UChaosPairedMovementExitCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	Super::Trigger_Implementation(Params);

	// 兜底自然超时退出（ExpirationSimTimeMs 到期且未经过显式 EndEffect）：
	// 通过即时回滚感知效果在同子步切入 Walking/Falling 之前清零水平推进速度并清空 PairedState，
	// 防止角色带着 1200 cm/s 残留速度进入 Walking 触发一段行走动画。
	const FPairedMovementSyncState* PairedState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FPairedMovementSyncState>();
	if (Simulation && PairedState && PairedState->SessionId != 0)
	{
		TSharedPtr<FPairedMovementControlEffect> CleanupEffect = MakeShared<FPairedMovementControlEffect>();
		CleanupEffect->SessionId = PairedState->SessionId;
		CleanupEffect->bEndSession = true;
		Simulation->QueueInstantMovementEffect_Internal(CleanupEffect, /*bShouldRollBack=*/true);
	}
}
