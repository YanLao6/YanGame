#include "YanChaosMoverBackend.h"

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/Character/ChaosCharacterInputs.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionWarpingTypes.h"
#include "Framework/Threading.h"
#include "GameFramework/PlayerController.h"
#include "MotionWarpingComponent.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanChaosMoverSimulation.h"
#include "YanMoverComponent.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanChaosMoverBackend)

namespace
{
	// 仅由游戏线程访问的同世界活跃后端表，按 UWorld 隔离以支持同进程多端 PIE。
	TMap<TObjectKey<const UWorld>, TArray<TWeakObjectPtr<UYanChaosMoverBackend>>> ActiveWallDragBackendsByWorld;

	bool HasLocalSimInputQueues(const FMoverDataCollection& LocalInputs)
	{
		if (const auto* Effects = LocalInputs.FindDataByType<FChaosNetInstantMovementEffectsQueue>();
			Effects && !Effects->Effects.IsEmpty())
		{
			return true;
		}
		if (const auto* Moves = LocalInputs.FindDataByType<FChaosNetLayeredMovesQueue>();
			Moves && !Moves->Moves.IsEmpty())
		{
			return true;
		}
		if (const auto* MoveInstances = LocalInputs.FindDataByType<FChaosNetLayeredMoveInstancesQueue>();
			MoveInstances && !MoveInstances->Moves.IsEmpty())
		{
			return true;
		}
		return false;
	}
}

UYanChaosMoverBackend::UYanChaosMoverBackend()
{
	SimulationClass = UYanChaosMoverSimulation::StaticClass();
}

UYanChaosMoverBackendComponent::UYanChaosMoverBackendComponent()
{
	InnerBackendClass = UYanChaosMoverBackend::StaticClass();
}

void UYanChaosMoverBackend::BeginDestroy()
{
	UnregisterActiveBackend();
	Super::BeginDestroy();
}

void UYanChaosMoverBackend::StartBackend()
{
	Super::StartBackend();
	RegisterActiveBackend();
}

void UYanChaosMoverBackend::StopBackend(const EEndPlayReason::Type EndPlayReason)
{
	UnregisterActiveBackend();
	ResetCachedSimStates();
	Super::StopBackend(EndPlayReason);
}

void UYanChaosMoverBackend::RegisterActiveBackend()
{
	Chaos::EnsureIsInGameThreadContext();

	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	const TObjectKey<const UWorld> WorldKey(World);
	if (RegisteredWorldKey == WorldKey)
	{
		return;
	}

	UnregisterActiveBackend();
	ActiveWallDragBackendsByWorld.FindOrAdd(WorldKey).AddUnique(this);
	RegisteredWorldKey = WorldKey;
}

void UYanChaosMoverBackend::UnregisterActiveBackend()
{
	if (RegisteredWorldKey == TObjectKey<const UWorld>())
	{
		return;
	}

	if (TArray<TWeakObjectPtr<UYanChaosMoverBackend>>* WorldList = ActiveWallDragBackendsByWorld.Find(RegisteredWorldKey))
	{
		WorldList->RemoveAllSwap([this](const TWeakObjectPtr<UYanChaosMoverBackend>& Entry)
		{
			return !Entry.IsValid() || Entry.Get() == this;
		});
		if (WorldList->IsEmpty())
		{
			ActiveWallDragBackendsByWorld.Remove(RegisteredWorldKey);
		}
	}
	RegisteredWorldKey = TObjectKey<const UWorld>();
}

void UYanChaosMoverBackend::ResetCachedSimStates()
{
	CachedPairContactState.Clear();
	CachedSceneState.Reset();
	CachedMovementMode = NAME_None;
	bHasConsumedOutput = false;
}

FWallDragPairContactState UYanChaosMoverBackend::ResolvePairContactStateForGameThread(const double CurrentSimTimeMs) const
{
	if (bHasConsumedOutput)
	{
		return CachedPairContactState;
	}
	if (const UMoverComponent* Mover = MoverComponent.Get())
	{
		return UYanChaosMoverSimulation::ResolveActivePairContactState(Mover->GetSyncState(), CurrentSimTimeMs);
	}
	return FWallDragPairContactState();
}

AActor* UYanChaosMoverBackend::GetOwnerActor() const
{
	if (const UMoverComponent* Mover = MoverComponent.Get())
	{
		return Mover->GetOwner();
	}
	return GetTypedOuter<AActor>();
}

void UYanChaosMoverBackend::SyncPairCollisionIgnoreToLocalSimInput(const double CurrentSimTimeMs)
{
	Chaos::EnsureIsInGameThreadContext();

	if (!Simulation || RegisteredWorldKey == TObjectKey<const UWorld>())
	{
		return;
	}

	FChaosMoverSimulationDefaultInputs* SimInputs = Simulation->GetLocalSimInput_Mutable().FindMutableDataByType<FChaosMoverSimulationDefaultInputs>();
	if (!SimInputs)
	{
		return;
	}

	const FWallDragPairContactState SelfContactState = ResolvePairContactStateForGameThread(CurrentSimTimeMs);
	if (!SelfContactState.IsValid())
	{
		return;
	}

	TArray<TWeakObjectPtr<UYanChaosMoverBackend>>* WorldList = ActiveWallDragBackendsByWorld.Find(RegisteredWorldKey);
	if (!WorldList)
	{
		return;
	}

	for (int32 Index = WorldList->Num() - 1; Index >= 0; --Index)
	{
		const UYanChaosMoverBackend* OtherBackend = (*WorldList)[Index].Get();
		if (!OtherBackend)
		{
			WorldList->RemoveAtSwap(Index, EAllowShrinking::No);
			continue;
		}
		if (OtherBackend == this)
		{
			continue;
		}

		const FWallDragPairContactState OtherContactState = OtherBackend->ResolvePairContactStateForGameThread(CurrentSimTimeMs);
		if (!FWallDragPairContactState::ShouldDisableContact(SelfContactState, OtherContactState))
		{
			continue;
		}

		if (const AActor* OtherOwner = OtherBackend->GetOwnerActor())
		{
			SimInputs->CollisionQueryParams.AddIgnoredActor(OtherOwner);
		}
	}
}

void UYanChaosMoverBackend::FilterSceneLocalSimInput(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData)
{
	Chaos::EnsureIsInGameThreadContext();

	if (!Simulation)
	{
		return;
	}

	const FMoverDataCollection& ConstLocalInput = Simulation->GetLocalSimInput();
	if (!HasLocalSimInputQueues(ConstLocalInput))
	{
		return;
	}

	FMoverSyncState SceneCheckState;
	if (bHasConsumedOutput)
	{
		SceneCheckState.MovementMode = CachedMovementMode;
		if (CachedSceneState.IsSet())
		{
			SceneCheckState.SyncStateCollection.AddDataByCopy(&CachedSceneState.GetValue());
		}
	}
	else if (const UMoverComponent* Mover = MoverComponent.Get())
	{
		SceneCheckState = Mover->GetSyncState();
	}

	const bool bRemoteInput = NetworkPhysicsComponent
		&& NetworkPhysicsComponent->HasServerWorld()
		&& !NetworkPhysicsComponent->IsLocallyControlled();

	if (UYanChaosMoverSimulation::ShouldFilterSceneInputs(SceneCheckState, TimeStep, InputData.InputCmd.InputCollection, bRemoteInput, &ConstLocalInput))
	{
		UYanChaosMoverSimulation::FilterLocalSimInputForScene(Simulation->GetLocalSimInput_Mutable());
	}
}

void UYanChaosMoverBackend::ProduceInputData(const int32 PhysicsStep, const int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData)
{
	Super::ProduceInputData(PhysicsStep, NumSteps, TimeStep, InputData);

	if (!Simulation || bWantsCreateSim || bWantsDestroySim)
	{
		return;
	}

	SyncPairCollisionIgnoreToLocalSimInput(TimeStep.BaseSimTimeMs);
	FilterSceneLocalSimInput(TimeStep, InputData);

	if (!NetworkPhysicsComponent || !NetworkPhysicsComponent->HasServerWorld() || NetworkPhysicsComponent->IsLocallyControlled())
	{
		return;
	}

	// LocalSimInput 只由本机后端在游戏线程产生，不随远端 InputCmd 覆写。
	FMoverDataCollection& Local = Simulation->GetLocalSimInput_Mutable();
	Local.RemoveDataByType(FChaosMoverLaunchInputs::StaticStruct());
	Local.RemoveDataByType(FMoverMotionWarpingInputs::StaticStruct());
	if (const auto* Launch = InputData.InputCmd.InputCollection.FindDataByType<FChaosMoverLaunchInputs>())
	{
		Local.AddDataByCopy(Launch);
	}
	const AActor* Owner = MoverComponent.IsValid() ? MoverComponent->GetOwner() : nullptr;
	if (const auto* Warping = Owner ? Owner->FindComponentByClass<UMotionWarpingComponent>() : nullptr)
	{
		auto& WarpInputs = Local.FindOrAddMutableDataByType<FMoverMotionWarpingInputs>();
		for (const FMotionWarpingTarget& Target : Warping->GetWarpTargets())
		{
			FMoverResolvedWarpTarget& Resolved = WarpInputs.WarpTargets.AddDefaulted_GetRef();
			const FTransform Transform = Target.GetTargetTrasform();
			Resolved.Name = Target.Name;
			Resolved.Location = Transform.GetLocation();
			Resolved.Rotation = Transform.GetRotation();
		}
	}
}

void UYanChaosMoverBackend::InitSimulation()
{
	ResetCachedSimStates();
	if (UYanMoverComponent* Mover = Cast<UYanMoverComponent>(&GetMoverComponent()))
	{
		if (!Mover->PrepareMovementConfiguration())
		{
			return;
		}
	}
	Super::InitSimulation();
}

void UYanChaosMoverBackend::ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData)
{
	Super::ConsumeOutputData(TimeStep, OutputData);

	if (OutputData.IsValid())
	{
		CachedPairContactState = UYanChaosMoverSimulation::ResolveActivePairContactState(OutputData.SyncState, TimeStep.BaseSimTimeMs);
		CachedMovementMode = OutputData.SyncState.MovementMode;
		if (const FContextualSceneMovementState* Scene = OutputData.SyncState.SyncStateCollection.FindDataByType<FContextualSceneMovementState>())
		{
			CachedSceneState = *Scene;
		}
		else
		{
			CachedSceneState.Reset();
		}
		bHasConsumedOutput = true;
	}

	APawn* Pawn = MoverComponent.IsValid() ? Cast<APawn>(MoverComponent->GetOwner()) : nullptr;
	if (!Pawn || !Pawn->HasAuthority() || !OutputData.IsValid() || TimeStep.bIsResimulating)
	{
		return;
	}

	for (const TSharedPtr<FMoverSimulationEventData>& Event : OutputData.Events)
	{
		const auto* Result = Event ? Event->CastTo<FMovementRequestResult>() : nullptr;
		if (!Result || Result->RequestId <= 0)
		{
			continue;
		}

		if (Result->TriggerId != 0)
		{
			// 发射请求序号由 Pawn 跨板统一分配，因此水位也覆盖跨板重复结果。
			if (FMoverPulseState::IsNewRequest(Result->RequestId, LastPublishedLaunchRequestId))
			{
				LastPublishedLaunchRequestId = Result->RequestId;
				if (auto* Triggers = Pawn->GetWorld()->GetSubsystem<UYanWorldTriggerSubsystem>())
				{
					Triggers->OnLaunchApplied.Broadcast(Pawn, Result->TriggerId, Result->RequestId);
				}
			}
		}
		else if (!PublishedBlinkRequestIds.Contains(Result->RequestId))
		{
			// 不同持续时间的 Blink 可以不按请求顺序完成，按 ID 去重而非比较完成水位。
			if (PublishedBlinkRequestIds.Num() == 32)
			{
				PublishedBlinkRequestIds.RemoveAt(0, EAllowShrinking::No);
			}
			PublishedBlinkRequestIds.Add(Result->RequestId);
			if (auto* Mover = Cast<UYanMoverComponent>(&GetMoverComponent()))
			{
				Mover->OnBlinkFinished.Broadcast(Result->RequestId);
			}
		}
	}
}

void UYanChaosMoverBackend::FinalizeFrame(const double ResultsTimeInMs)
{
	Super::FinalizeFrame(ResultsTimeInMs);

	APawn* Pawn = MoverComponent.IsValid() ? Cast<APawn>(MoverComponent->GetOwner()) : nullptr;
	if (!Pawn || Pawn->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	const auto* State = GetMoverComponent().GetSyncState().SyncStateCollection.FindDataByType<FYanWorldTriggerState>();
	if (APlayerController* Controller = Cast<APlayerController>(Pawn->GetController()); Controller && Controller->IsLocalController())
	{
		const float CameraYaw = State ? State->TeleportCameraYaw : 0.f;
		const float DeltaYaw = FMath::FindDeltaAngleDegrees(AppliedTeleportCameraYaw, CameraYaw);
		if (!FMath::IsNearlyZero(DeltaYaw))
		{
			FRotator Rotation = Controller->GetControlRotation();
			Rotation.Yaw += DeltaYaw;
			Controller->SetControlRotation(Rotation);
			AppliedTeleportCameraYaw = CameraYaw;
		}
	}

	if (TeleportPresentation.Update(State))
	{
		if (auto* Triggers = Pawn->GetWorld()->GetSubsystem<UYanWorldTriggerSubsystem>())
		{
			Triggers->OnTeleportPresented.Broadcast(Pawn, State->LastTeleportTriggerId, State->LastTeleportDestinationId);
		}
	}
}
