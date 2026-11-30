#include "YanChaosMoverBackend.h"

#include "ChaosMover/Character/ChaosCharacterInputs.h"
#include "DefaultMovementSet/LayeredMoves/AnimRootMotionWarpingTypes.h"
#include "GameFramework/PlayerController.h"
#include "MotionWarpingComponent.h"
#include "MoverMode/WorldTrigger/YanWorldTriggerState.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanChaosMoverSimulation.h"
#include "YanMoverComponent.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanChaosMoverBackend)

UYanChaosMoverBackend::UYanChaosMoverBackend()
{
	SimulationClass = UYanChaosMoverSimulation::StaticClass();
}

UYanChaosMoverBackendComponent::UYanChaosMoverBackendComponent()
{
	InnerBackendClass = UYanChaosMoverBackend::StaticClass();
}

void UYanChaosMoverBackend::ProduceInputData(const int32 PhysicsStep, const int32 NumSteps, const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationInputData& InputData)
{
	Super::ProduceInputData(PhysicsStep, NumSteps, TimeStep, InputData);

	if (!Simulation || !NetworkPhysicsComponent || !NetworkPhysicsComponent->HasServerWorld() || NetworkPhysicsComponent->IsLocallyControlled())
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
