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
	static constexpr float RangeCm = 100.0f;

	explicit UThrowTargetingSelection(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{
		ShapeType = ETargetingAOEShape::Sphere;
		Radius = RangeCm;
		CollisionObjectTypes.Add(UEngineTypes::ConvertToObjectType(ECC_Pawn));
		bIgnoreSourceActor = true;
	}
};

#undef UE_API
