#pragma once

#include "CoreMinimal.h"
#include "MoverDataModelTypes.h"
#include "PairedMovement/PairedMovementTypes.h"

class UChaosMoverSimulation;

namespace UE::PairedMovement::Private
{
	namespace WallBlackboardKeys
	{
		inline const FName PendingWallImpact(TEXT("PairedMovement_PendingWallImpact"));
		inline const FName LastWallProbe(TEXT("PairedMovement_LastWallProbe"));
	}

	/** 撞墙转换器在同子步 Evaluate -> Trigger 间传递的瞬态探测结果（不跨帧依赖）。 */
	struct FPendingWallImpact
	{
		int32 ServerFrame = INDEX_NONE;
		uint64 SessionId = 0;
		EPairedWallState WallState = EPairedWallState::None;
		FVector WallNormal = FVector::ZeroVector;
		FVector InitialDirection = FVector::ForwardVector;
	};

	/** 贴墙模式在同子步 GenerateMove -> Evaluate -> SimulationTick 间共享的瞬态墙面探测结果。 */
	struct FWallProbeResult
	{
		int32 ServerFrame = INDEX_NONE;
		uint64 SessionId = 0;
		bool bHasWallContact = false;
		bool bBlockedBySharpCorner = false;
		FVector EffectiveWallNormal = FVector::ZeroVector;
		double WallDistance = 0.0;
	};

	FVector ComputeControlRightWorld(const FCharacterDefaultInputs* CharacterInputs);
	FVector ComputeControlForwardWorld(const FCharacterDefaultInputs* CharacterInputs);

	bool ProbeForwardWall_PhysicsThread(
		const UChaosMoverSimulation* Simulation,
		const FVector& StartLocation,
		const FVector& TravelDirection,
		const FPairedWallDragParams& WallParams,
		FVector& OutHitNormal);
}
