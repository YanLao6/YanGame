#pragma once

#include "Tasks/TargetingSelectionTask_AOE.h"
#include "ThrowTargetingSelection.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 投技 Targeting Preset 的 Pawn 候选查询。 */
UCLASS(MinimalAPI)
class UThrowTargetingSelection : public UTargetingSelectionTask_AOE
{
	GENERATED_BODY()

public:
	static constexpr float ClientRangeCm = 100.0f;
	static constexpr float ServerRangeCm = 250.0f;
	static constexpr float RangeCm = ClientRangeCm;

	explicit UThrowTargetingSelection(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{
		ShapeType = ETargetingAOEShape::Sphere;
		Radius = ServerRangeCm;
		CollisionObjectTypes.Add(UEngineTypes::ConvertToObjectType(ECC_Pawn));
		bIgnoreSourceActor = true;
	}
};

#undef UE_API
