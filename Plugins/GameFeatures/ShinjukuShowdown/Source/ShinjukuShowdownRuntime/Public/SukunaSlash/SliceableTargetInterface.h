#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "SukunaSlash/SukunaSlashTypes.h"

#include "SliceableTargetInterface.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

UINTERFACE(MinimalAPI, BlueprintType, meta = (CannotImplementInterfaceInBlueprint))
class USliceableTargetInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * 可被宿傩斩击与伏魔御厨子领域展开破坏的目标统一契约。
 */
class ISliceableTargetInterface
{
	GENERATED_BODY()

public:
	/** 当前目标是否具备可被斩击破坏的资格。 */
	virtual bool CanBeSliced() const = 0;

	/**
	 * 在权威端提交一次世界空间有界斩击请求。
	 *
	 * @param WorldSlash 世界空间有界刀面参数
	 * @return true 表示请求已受理并下发至 Chaos 破坏场；false 表示目标不可破坏或不在权威端
	 */
	virtual bool TrySubmitWorldSlice(const FWorldBoundedSlash& WorldSlash) = 0;
};

#undef UE_API
