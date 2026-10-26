#pragma once

#include "CoreMinimal.h"
#include "MoverTypes.h"
#include "AimControlInputs.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 独立的 Mover 输入数据块，由所属输入组件写入并随 InputCollection 复制。 */
USTRUCT(BlueprintType)
struct FAimControlInputs : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	/** AimControlComponent 独占写入；相机偏移相对 Pawn 视点，服务器限制其范围。 */
	UPROPERTY()
	bool bHasAimControl = false;

	UPROPERTY()
	int8 AimControlThrottle = 0;

	UPROPERTY()
	FVector AimCameraOffset = FVector::ZeroVector;

	UPROPERTY()
	FRotator AimCameraRotation = FRotator::ZeroRotator;

	//~Begin FMoverDataStructBase Interface
	UE_API virtual FMoverDataStructBase* Clone() const override;
	UE_API virtual bool                  NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override;
	UE_API virtual UScriptStruct*        GetScriptStruct() const override;
	UE_API virtual bool                  ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override;
	UE_API virtual void                  Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override;
	UE_API virtual void                  Merge(const FMoverDataStructBase& From) override;
	UE_API virtual void                  ToString(FAnsiStringBuilderBase& Out) const override;
	UE_API virtual void                  AddReferencedObjects(FReferenceCollector& Collector) override;
	//~End FMoverDataStructBase Interface
};

template <>
struct TStructOpsTypeTraits<FAimControlInputs> : public TStructOpsTypeTraitsBase2<FAimControlInputs>
{
	enum
	{
		WithNetSerializer = true
	};
};

#undef UE_API
