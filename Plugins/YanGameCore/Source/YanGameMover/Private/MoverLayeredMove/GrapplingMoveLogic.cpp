#include "MoverLayeredMove/GrapplingMoveLogic.h"

#include "MoverComponent.h"
#include "MoverDataModelTypes.h"
#include "MoverLibrary/MoverQueryLibrary.h"
#include "MoverSyncState.h"
#include "MoverTypes.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GrapplingMoveLogic)

void UGrappleLayeredMoveLogic::RegisterWithMover(UMoverComponent* Mover)
{
	if (!Mover)
	{
		return;
	}

	// Mover 的注册入口可反射调用，但未导出原生链接符号。
	static const FName RegisterFunctionName = GET_FUNCTION_NAME_CHECKED(UMoverComponent, K2_RegisterMove);
	UFunction* RegisterFunction = Mover->FindFunction(RegisterFunctionName);
	const FClassProperty* MoveClassParam = RegisterFunction ? FindFProperty<FClassProperty>(RegisterFunction, TEXT("MoveClass")) : nullptr;
	if (ensure(MoveClassParam))
	{
		FStructOnScope Params(RegisterFunction);
		MoveClassParam->SetObjectPropertyValue_InContainer(Params.GetStructMemory(), StaticClass());
		Mover->ProcessEvent(RegisterFunction, Params.GetStructMemory());
	}
}

bool UGrappleLayeredMoveLogic::GenerateMove_Implementation(const FMoverTimeStep& TimeStep, UMoverBlackboard* SimBlackboard, const FMoverTickStartData& StartState, FProposedMove& OutProposedMove)
{
	// 锚点与角色状态来自同一仿真帧，回滚时不重新采样游戏线程的目标位置。
	const FYanCharacterInputs* Inputs = StartState.InputCmd.InputCollection.FindDataByType<FYanCharacterInputs>();
	if (!Inputs || !Inputs->bIsGrapplingActive)
	{
		return false;
	}

	const FMoverDefaultSyncState* SyncState = StartState.SyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	if (!SyncState)
	{
		return false;
	}

	const float DeltaSeconds = TimeStep.StepMs * 0.001f;
	const FVector ToAnchor = Inputs->GrappleAnchorPoint - SyncState->GetLocation_WorldSpace();
	const double Distance = ToAnchor.Size();
	const FVector AnchorDirection = Distance > 0.0001 ? ToAnchor / Distance : FVector::UpVector;
	FVector Velocity = SyncState->GetVelocity_WorldSpace();
	Velocity += UMoverQueryLibrary::GetGravityFromBlackboard(SimBlackboard) * DeltaSeconds;
	Velocity += AnchorDirection * PullAcceleration * DeltaSeconds;

	const double Speed = Velocity.Size();
	if (Speed > MaxSwingSpeed && Speed > 0.0)
	{
		Velocity *= MaxSwingSpeed / Speed;
	}

	OutProposedMove.LinearVelocity = Velocity;
	OutProposedMove.MixMode = EMoveMixMode::OverrideVelocity;
	return true;
}
