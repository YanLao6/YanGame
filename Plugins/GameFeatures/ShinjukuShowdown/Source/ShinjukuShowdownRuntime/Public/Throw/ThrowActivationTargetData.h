#pragma once

#include "Abilities/GameplayAbilityTargetTypes.h"

#include "ThrowActivationTargetData.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class FArchive;

/**
 * UGameplayAbility_Throw激活时由客户端随 GAS TargetData 上报的物理帧戳，
 * 用于权威端等待 ChaosMover 推进至同一服务端物理帧后再执行选人与对齐。
 */
USTRUCT()
struct FThrowActivationTargetData : public FGameplayAbilityTargetData
{
	GENERATED_BODY()

	/** 客户端按下投技时本地 Mover 已 Finalize 到游戏线程的服务端物理帧号。 */
	UPROPERTY()
	int32 TargetServerFrame = INDEX_NONE;

	//~Begin FGameplayAbilityTargetData Interface
	UE_API bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);

	virtual UScriptStruct* GetScriptStruct() const override
	{
		return FThrowActivationTargetData::StaticStruct();
	}
	//~End FGameplayAbilityTargetData Interface
};

template <>
struct TStructOpsTypeTraits<FThrowActivationTargetData> : public TStructOpsTypeTraitsBase2<FThrowActivationTargetData>
{
	enum
	{
		WithNetSerializer = true
	};
};

#undef UE_API
