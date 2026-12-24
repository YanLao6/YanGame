#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SliceableTargetInterface.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class ASliceableBuildingActor;

UINTERFACE(MinimalAPI, BlueprintType, meta = (CannotImplementInterfaceInBlueprint))
class USliceableTargetInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * 可被宿傩斩击切开的目标统一契约。
 *
 * 建筑锚定主体与切分出的动态大块刚体均实现该接口，使技能层无需区分二者即可递归斩击。
 */
class ISliceableTargetInterface
{
	GENERATED_BODY()

public:
	/** 当前目标是否仍具备可斩击资格（Debris 降级块或正在销毁的块返回 false）。 */
	virtual bool CanBeSliced() const = 0;

	/** 返回目标归属的根建筑 Actor。 */
	virtual ASliceableBuildingActor* GetOwningBuilding() const = 0;

	/** 返回目标在归属建筑内的权威 PieceId（原始底座为 0）。 */
	virtual int32 GetSlicePieceId() const = 0;

	/**
	 * 在权威端提交一次世界空间有界斩击请求。
	 *
	 * @param WorldSlash 世界空间有界刀面参数
	 * @return true 表示请求已受理（进入异步或同步切割流程）；false 表示目标当前不可切或不在权威端
	 */
	virtual bool TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash) = 0;
};

#undef UE_API
