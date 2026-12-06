#include "MoverMode/ContextualSceneMovement.h"

#include "Animation/AnimMontage.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Utilities/ChaosMoverQueryUtils.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionLayeredMove.h"
#include "Engine/World.h"
#include "MoveLibrary/FloorQueryUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "MoveLibrary/WaterMovementUtils.h"
#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContextualSceneMovement)

namespace
{
	const FContextualScenePrediction* GetNewPrediction(const FMoverTickStartData& StartState)
	{
		const auto* Input = StartState.InputCmd.InputCollection.FindDataByType<FContextualScenePrediction>();
		const auto* Scene = StartState.SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		return Input && Input->RequestId != 0 && !Input->bAbort && (!Scene || Scene->PredictionId != Input->RequestId) ? Input : nullptr;
	}
}

FMoverDataStructBase* FContextualScenePrediction::Clone() const
{
	return new FContextualScenePrediction(*this);
}

UScriptStruct* FContextualScenePrediction::GetScriptStruct() const
{
	return StaticStruct();
}

bool FContextualScenePrediction::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	if (Ar.IsLoading())
	{
		*this = FContextualScenePrediction();
	}
	bOutSuccess = true;
	return true;
}

bool FContextualScenePrediction::ShouldReconcile(const FMoverDataStructBase&) const
{
	return false;
}

void FContextualScenePrediction::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, const float Pct)
{
	*this = static_cast<const FContextualScenePrediction&>(Pct < 1.f ? From : To);
}

void FContextualScenePrediction::Merge(const FMoverDataStructBase& From)
{
	const auto& Other = static_cast<const FContextualScenePrediction&>(From);
	if (Other.RequestId != 0 || Other.bAbort)
	{
		*this = Other;
	}
}

FMoverDataStructBase* FContextualSceneMovementState::Clone() const
{
	return new FContextualSceneMovementState(*this);
}

UScriptStruct* FContextualSceneMovementState::GetScriptStruct() const
{
	return StaticStruct();
}

bool FContextualSceneMovementState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << PredictionId << SceneId << ReleaseTimeMs << ModeName << AlignedLocation << AlignedRotation;
	bOutSuccess = !Ar.IsError();
	return bOutSuccess;
}

bool FContextualSceneMovementState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const auto& Other = static_cast<const FContextualSceneMovementState&>(AuthorityState);
	return SceneId != Other.SceneId || ReleaseTimeMs != Other.ReleaseTimeMs || ModeName != Other.ModeName
	       || !AlignedLocation.Equals(Other.AlignedLocation) || !AlignedRotation.Equals(Other.AlignedRotation);
}

void FContextualSceneMovementState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	*this = static_cast<const FContextualSceneMovementState&>(Pct < 1.f ? From : To);
}

bool FContextualSceneMovementState::IsLocked(const FMoverSyncState& State, double TimeMs)
{
	const auto* Scene = State.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
	return Scene && Scene->ReleaseTimeMs > TimeMs;
}

FName FContextualSceneMovementState::GetEffectiveModeName(const FName InModeName)
{
	return InModeName.IsNone() ? UContextualSceneMovementMode::ModeName : InModeName;
}

bool FContextualSceneMovementState::IsInSceneMode(const FMoverSyncState& State)
{
	if (const auto* Scene = State.SyncStateCollection.FindDataByType<FContextualSceneMovementState>())
	{
		return State.MovementMode == GetEffectiveModeName(Scene->ModeName);
	}
	return State.MovementMode == UContextualSceneMovementMode::ModeName;
}

bool FContextualSceneAlignmentEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& Params, FMoverSyncState& OutputState)
{
	if (DurationMs <= 0.f)
	{
		if (auto* Scene = OutputState.SyncStateCollection.FindMutableDataByType<FContextualSceneMovementState>();
			Scene && (bPrediction ? Scene->SceneId == 0 && (RequestId == 0 || Scene->PredictionId == RequestId) : Scene->SceneId == RequestId))
		{
			Scene->ReleaseTimeMs = 0;
			return true;
		}
		return false;
	}

	if (!Super::ApplyMovementEffect_Async(Params, OutputState))
	{
		return false;
	}

	auto*      Pose     = OutputState.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>();
	const bool bAligned = Pose && Pose->GetLocation_WorldSpace().Equals(TargetLocation, UE_KINDA_SMALL_NUMBER)
	                      && Pose->GetOrientation_WorldSpace().Quaternion().Equals(TargetRotation.Quaternion(), UE_KINDA_SMALL_NUMBER);
	auto& Scene = OutputState.SyncStateCollection.FindOrAddMutableDataByType<FContextualSceneMovementState>();
	if (bPrediction)
	{
		Scene.PredictionId = RequestId;
		Scene.SceneId      = 0;
		Scene.ModeName     = FContextualSceneMovementState::GetEffectiveModeName(ModeName);
	}
	else if (bAligned)
	{
		Scene.SceneId  = RequestId;
		Scene.ModeName = FContextualSceneMovementState::GetEffectiveModeName(ModeName);
	}
	Scene.ReleaseTimeMs = bAligned ? Params.TimeStep->BaseSimTimeMs + DurationMs : 0;
	if (bAligned)
	{
		Scene.AlignedLocation = TargetLocation;
		Scene.AlignedRotation = TargetRotation;
		Pose->SetTransforms_WorldSpace(TargetLocation, TargetRotation, FVector::ZeroVector, FVector::ZeroVector);
		OutputState.LayeredMoves.Reset();
		OutputState.LayeredMoveInstances.Reset();
	}
	return true;
}

FInstantMovementEffect* FContextualSceneAlignmentEffect::Clone() const
{
	return new FContextualSceneAlignmentEffect(*this);
}

UScriptStruct* FContextualSceneAlignmentEffect::GetScriptStruct() const
{
	return StaticStruct();
}

void FContextualSceneAlignmentEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
	Ar << RequestId << DurationMs << ModeName << bPrediction;
}

const FName UContextualSceneMovementMode::ModeName(TEXT("ContextualScene"));

UContextualSceneMovementMode::UContextualSceneMovementMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
	GameplayTags.AddTag(Mover_IsOnGround);
	Transitions.Add(CreateDefaultSubobject<UContextualSceneExitTransition>(TEXT("ExitScene")));
}

void UContextualSceneMovementMode::GenerateMove_Implementation(const FMoverSimContext&    SimContext,
                                                               const FMoverTickStartData& StartState,
                                                               const FMoverTimeStep&      TimeStep,
                                                               FProposedMove&             OutProposedMove) const
{
	OutProposedMove = FProposedMove();
}

void UContextualSceneMovementMode::SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState)
{
	const FMoverDefaultSyncState* StartingSyncState = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!StartingSyncState)
	{
		return;
	}

	FMoverDefaultSyncState& OutputSyncState   = OutputState.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
	OutputSyncState                           = *StartingSyncState;
	OutputState.MovementEndState.RemainingMs  = 0.0f;
	OutputState.MovementEndState.NextModeName = Params.StartState.SyncState.MovementMode;

	const FChaosMoverSimulationDefaultInputs* DefaultSimInputs = Simulation
	? Simulation->GetLocalSimInput().FindDataByType<FChaosMoverSimulationDefaultInputs>()
	: nullptr;
	const float DeltaSeconds = Params.TimeStep.StepMs * 0.001f;
	if (!DefaultSimInputs || DeltaSeconds <= UE_SMALL_NUMBER)
	{
		OutputSyncState.SetTransforms_WorldSpace(
			StartingSyncState->GetLocation_WorldSpace(),
			StartingSyncState->GetOrientation_WorldSpace(),
			FVector::ZeroVector,
			FVector::ZeroVector);
		return;
	}

	const FProposedMove& ProposedMove   = Params.ProposedMove;
	const bool           bHasRootMotion = (ProposedMove.MixMode == EMoveMixMode::OverrideAll)
	                                      || !ProposedMove.LinearVelocity.IsNearlyZero()
	                                      || !ProposedMove.AngularVelocityDegrees.IsNearlyZero();

	FVector  TargetPosition        = StartingSyncState->GetLocation_WorldSpace();
	FRotator TargetOrientation     = StartingSyncState->GetOrientation_WorldSpace();
	FVector  TargetVelocity        = FVector::ZeroVector;
	FVector  TargetAngularVelocity = FVector::ZeroVector;

	// 场景模式不运行 Walking 的地面扫描；约束和贴地修正都需要相对当前胶囊位置的距离。
	FFloorCheckResult FloorResult;
	FWaterCheckResult WaterResult;
	if (DefaultSimInputs->World)
	{
		const float ExpectedFloorDistance = GetExpectedFloorDistance();
		const UE::ChaosMover::Utils::FFloorSweepParams SweepParams{
			.ResponseParams     = DefaultSimInputs->CollisionResponseParams,
			.QueryParams        = DefaultSimInputs->CollisionQueryParams,
			.Location           = TargetPosition,
			.DeltaPos           = FVector::ZeroVector,
			.UpDir              = DefaultSimInputs->UpDir,
			.World              = DefaultSimInputs->World,
			.QueryDistance      = 1.5f * ExpectedFloorDistance,
			.QueryRadius        = FMath::Min(GetGroundQueryRadius(), FMath::Max(DefaultSimInputs->PawnCollisionRadius - 5.0f, 0.0f)),
			.MaxWalkSlopeCosine = GetMaxWalkSlopeCosine(),
			.TargetHeight       = ExpectedFloorDistance,
			.CollisionChannel   = DefaultSimInputs->CollisionChannel
		};
		UE::ChaosMover::Utils::FloorSweep_Internal(SweepParams, FloorResult, WaterResult);
	}
	if (UMoverBlackboard* SimBlackboard = Simulation->GetBlackboard_Mutable())
	{
		SimBlackboard->Set(CommonBlackboard::LastFloorResult, FloorResult);
		SimBlackboard->Set(CommonBlackboard::LastWaterResult, WaterResult);
		SimBlackboard->Set(UE::ChaosMover::Blackboard::GroundDynamicsInfo, UE::ChaosMover::FGroundDynamicsInfo(FloorResult));
	}

	if (bHasRootMotion)
	{
		TargetPosition        += ProposedMove.LinearVelocity * DeltaSeconds;
		TargetVelocity        = ProposedMove.LinearVelocity - DefaultSimInputs->PhysicsObjectGravity * FVector::UpVector * DeltaSeconds;
		TargetAngularVelocity = ProposedMove.AngularVelocityDegrees;
		if (!ProposedMove.AngularVelocityDegrees.IsNearlyZero())
		{
			const FQuat DeltaQuat = FQuat::MakeFromRotationVector(FMath::DegreesToRadians(ProposedMove.AngularVelocityDegrees * DeltaSeconds));
			TargetOrientation     = (DeltaQuat * TargetOrientation.Quaternion()).Rotator();
		}
	}
	else
	{
		const FVector UpDirection           = DefaultSimInputs->UpDir;
		const FVector PriorVerticalVelocity = StartingSyncState->GetVelocity_WorldSpace().ProjectOnToNormal(UpDirection);
		const FVector ProjectedVelocity     = PriorVerticalVelocity + DefaultSimInputs->Gravity * DeltaSeconds;
		TargetVelocity                      = ProjectedVelocity - DefaultSimInputs->PhysicsObjectGravity * FVector::UpVector * DeltaSeconds;

		if (FloorResult.IsWalkableFloor())
		{
			const float InitialHeightAboveFloor = FloorResult.FloorDist - GetTargetHeight();
			TargetPosition                      -= UpDirection * InitialHeightAboveFloor;
		}
		else
		{
			TargetPosition += ProjectedVelocity * DeltaSeconds;
		}
	}

	OutputSyncState.SetTransforms_WorldSpace(TargetPosition, TargetOrientation, TargetVelocity, TargetAngularVelocity);
}

UContextualSceneEnterTransition::UContextualSceneEnterTransition(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UContextualSceneEnterTransition::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	if (FContextualSceneMovementState::IsLocked(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs))
	{
		const auto* Scene = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		return FTransitionEvalResult(FContextualSceneMovementState::GetEffectiveModeName(Scene ? Scene->ModeName : NAME_None));
	}
	if (const FContextualScenePrediction* Input = GetNewPrediction(Params.StartState))
	{
		return FTransitionEvalResult(FContextualSceneMovementState::GetEffectiveModeName(Input->ModeName));
	}
	return FTransitionEvalResult::NoTransition;
}

void UContextualSceneEnterTransition::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation || FContextualSceneMovementState::IsLocked(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs))
	{
		return;
	}
	if (const FContextualScenePrediction* Input = GetNewPrediction(Params.StartState))
	{
		const auto Effect      = MakeShared<FContextualSceneAlignmentEffect>();
		Effect->TargetLocation = Input->Location;
		Effect->TargetRotation = Input->Rotation;
		Effect->ModeName       = FContextualSceneMovementState::GetEffectiveModeName(Input->ModeName);
		Effect->RequestId      = Input->RequestId;
		Effect->DurationMs     = 750.f;
		Effect->bPrediction    = true;
		Simulation->QueueInstantMovementEffect_Internal(Effect);
	}
}

UContextualSceneExitTransition::UContextualSceneExitTransition(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bSupportsAsync = true;
}

FTransitionEvalResult UContextualSceneExitTransition::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	const auto* Input = Params.StartState.InputCmd.InputCollection.FindDataByType<FContextualScenePrediction>();
	const auto* Scene = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
	if (const bool bAbortPrediction = Input && Input->bAbort && (!Scene || Scene->SceneId == 0);
		!bAbortPrediction && FContextualSceneMovementState::IsLocked(Params.StartState.SyncState, Params.TimeStep.BaseSimTimeMs))
	{
		return FTransitionEvalResult::NoTransition;
	}

	FFloorCheckResult FloorResult;
	if (Simulation)
	{
		if (const UMoverBlackboard* SimBlackboard = Simulation->GetBlackboard())
		{
			SimBlackboard->TryGet(CommonBlackboard::LastFloorResult, FloorResult);
		}
	}
	return FTransitionEvalResult(FloorResult.IsWalkableFloor() ? DefaultModeNames::Walking : DefaultModeNames::Falling);
}

void UContextualSceneExitTransition::Trigger_Implementation(const FSimulationTickParams& Params)
{
	if (!Simulation)
	{
		return;
	}
	const auto* Input = Params.StartState.InputCmd.InputCollection.FindDataByType<FContextualScenePrediction>();
	if (const auto* Scene = Params.StartState.SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		Input && Input->bAbort && Scene && Scene->SceneId == 0 && Scene->ReleaseTimeMs > 0)
	{
		const auto Effect   = MakeShared<FContextualSceneAlignmentEffect>();
		Effect->RequestId   = Scene->PredictionId;
		Effect->DurationMs  = 0.f;
		Effect->bPrediction = true;
		Simulation->QueueInstantMovementEffect_Internal(Effect);
	}
}

namespace UE::YanMover::ContextualScene
{
	float GetEventSchedulingDelaySeconds(const AActor* Owner)
	{
		if (!Owner)
		{
			return 0.f;
		}

		if (const UWorld* World = Owner->GetWorld(); !World || World->GetNetMode() == NM_Standalone)
		{
			return 0.f;
		}

		if (const UNetworkPhysicsSettingsComponent* SettingsComp = Owner->FindComponentByClass<UNetworkPhysicsSettingsComponent>())
		{
			return SettingsComp->GetSettings().GeneralSettings.EventSchedulingMinDelaySeconds;
		}

		return UPhysicsSettings::Get()->PhysicsPrediction.MaxSupportedLatencyPrediction;
	}

	bool SubmitAlignmentEffect(UMoverComponent& Mover, const FContextualSceneAlignmentEffect& Effect, const float DelaySeconds)
	{
		const AActor* Owner = Mover.GetOwner();
		if (!Owner)
		{
			return false;
		}

		if (UNetworkPhysicsComponent* NetPhysics = Owner->FindComponentByClass<UNetworkPhysicsComponent>())
		{
			FChaosMoverInstantMovementEffectAction Action;
			Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
			Action.Effect.InitializeAsScriptStruct(FContextualSceneAlignmentEffect::StaticStruct(), reinterpret_cast<const uint8*>(&Effect));
			NetPhysics->EnqueueScheduledAction_External(Action, 0u, DelaySeconds, true);
			return true;
		}

		if (const UWorld* World = Mover.GetWorld(); World && World->GetNetMode() == NM_Standalone)
		{
			Mover.QueueInstantMovementEffect(FQueueInstantMovementEffectParams(MakeShared<FContextualSceneAlignmentEffect>(Effect)));
			return true;
		}

		return false;
	}

	bool IsAlignedToScene(const UMoverComponent* Mover, const uint32 SceneId)
	{
		if (!Mover || SceneId == 0)
		{
			return false;
		}

		const FMoverSyncState& SyncState = Mover->GetSyncState();
		const auto*            Scene     = SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>();
		// 对齐 Effect 只有在仿真确认落位后才会写入正的 ReleaseTimeMs。
		return Scene && Scene->SceneId == SceneId && Scene->ReleaseTimeMs > 0
		       && FContextualSceneMovementState::IsInSceneMode(SyncState);
	}

	bool QueueSimDrivenAnimRootMotion(UMoverComponent& Mover, UAnimMontage& AnimMontage, const float StartingMontagePosition, float& OutDelaySeconds, bool& bOutUsesSimDriven)
	{
		OutDelaySeconds   = 0.f;
		bOutUsesSimDriven = false;

		if (!Mover.IsBackendAsync())
		{
			return false;
		}

		// 同一时间仅允许一个蒙太奇 RootMotion LayeredMove 生效。
		Mover.CancelFeaturesWithTag(Mover_AnimRootMotion_Montage, /* bRequireExactMatch= */ false);

		// 引擎中 FLayeredMove_AnimRootMotion_SimDriven::OnStart_Async 未标记 MOVER_API，
		// 通过 UScriptStruct 在 Mover 模块内构造以避免跨模块直接引用其虚表。
		const UScriptStruct*                    MoveStruct = nullptr;
		TSharedPtr<FLayeredMove_AnimRootMotion> AnimRootMotionMove;
		if (UScriptStruct* SimDrivenStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Mover.LayeredMove_AnimRootMotion_SimDriven")))
		{
			void* RawMemory = FMemory::Malloc(SimDrivenStruct->GetStructureSize(), SimDrivenStruct->GetMinAlignment());
			SimDrivenStruct->InitializeStruct(RawMemory);
			AnimRootMotionMove = TSharedPtr<FLayeredMove_AnimRootMotion>(
				static_cast<FLayeredMove_AnimRootMotion*>(RawMemory),
				[SimDrivenStruct](FLayeredMove_AnimRootMotion* Ptr)
				{
					if (Ptr)
					{
						SimDrivenStruct->DestroyStruct(Ptr);
						FMemory::Free(Ptr);
					}
				});
			MoveStruct        = SimDrivenStruct;
			bOutUsesSimDriven = true;
		}
		else
		{
			AnimRootMotionMove = MakeShared<FLayeredMove_AnimRootMotion>();
			MoveStruct         = FLayeredMove_AnimRootMotion::StaticStruct();
		}

		AnimRootMotionMove->MontageState.Montage                 = &AnimMontage;
		AnimRootMotionMove->MontageState.PlayRate                = 1.f;
		AnimRootMotionMove->MontageState.StartingMontagePosition = StartingMontagePosition;
		AnimRootMotionMove->MontageState.CurrentPosition         = StartingMontagePosition;
		AnimRootMotionMove->MontageState.BlendOutTimeSeconds     = AnimMontage.GetDefaultBlendOutTime();
		AnimRootMotionMove->MontageState.bEnableAutoBlendOut     =
			AnimMontage.CompositeSections.IsEmpty() || AnimMontage.CompositeSections.Last().NextSectionName == NAME_None;
#if !UE_BUILD_SHIPPING
		AnimRootMotionMove->MontageState.Debug_MontageName = AnimMontage.GetFName();
#endif

		const float RemainingUnscaledSeconds = FMath::Max(0.f, AnimMontage.GetPlayLength() - StartingMontagePosition);
		AnimRootMotionMove->DurationMs       = (RemainingUnscaledSeconds / FMath::Abs(AnimMontage.RateScale)) * 1000.f;
		AnimRootMotionMove->MixMode          = EMoveMixMode::OverrideAll;

		const AActor* OwnerActor = Mover.GetOwner();
		if (UNetworkPhysicsComponent* NetPhysics = OwnerActor ? OwnerActor->FindComponentByClass<UNetworkPhysicsComponent>() : nullptr)
		{
			FChaosMoverLayeredMoveAction Action;
			Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
			Action.Move.InitializeAsScriptStruct(MoveStruct, reinterpret_cast<const uint8*>(AnimRootMotionMove.Get()));

			OutDelaySeconds = GetEventSchedulingDelaySeconds(OwnerActor);
			NetPhysics->EnqueueScheduledAction_External(Action, /* SourceId = */ 0u, OutDelaySeconds, /* bReliable = */ true);
			return true;
		}

		if (const UWorld* World = Mover.GetWorld(); World && World->GetNetMode() == NM_Standalone)
		{
			Mover.QueueLayeredMove(FQueueLayeredMoveParams(AnimRootMotionMove));
			return true;
		}

		return false;
	}
}
