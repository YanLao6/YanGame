#include "MoverEffect/YanFatigueEffects.h"

#include "MoverSimulationTypes.h"
#include "UObject/CoreNet.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanFatigueEffects)

namespace
{
	bool TryConsumePulse(FMoverSyncState& SyncState, const FGameplayTag Channel, const int32 RequestId)
	{
		if (RequestId == 0)
		{
			return true;
		}
		if (!Channel.IsValid() || RequestId < 0)
		{
			return false;
		}
		return SyncState.SyncStateCollection.FindOrAddMutableDataByType<FMoverPulseState>().TryConsume(Channel, RequestId);
	}

	void SerializeEffectTag(FArchive& Ar, FGameplayTag& Tag)
	{
		// 瞬时效果的序列化接口仅提供 FArchive，按标签名传输。
		FName Name = Tag.GetTagName();
		if (!UPackageMap::StaticSerializeName(Ar, Name))
		{
			Ar.SetError();
			return;
		}
		if (Ar.IsLoading())
		{
			Tag = FGameplayTag::RequestGameplayTag(Name, /*ErrorIfNotFound=*/false);
			if (!Name.IsNone() && !Tag.IsValid())
			{
				Ar.SetError();
			}
		}
	}

	void SerializeChannels(FArchive& Ar, FGameplayTag& FatigueChannel, FGameplayTag& PulseChannel, int32& PulseRequestId)
	{
		SerializeEffectTag(Ar, FatigueChannel);
		Ar << PulseRequestId;
		if (PulseRequestId != 0)
		{
			SerializeEffectTag(Ar, PulseChannel);
		}
		else if (Ar.IsLoading())
		{
			PulseChannel = FGameplayTag();
		}
	}
}

bool FYanFatigueVelocityEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	// 先记账再施加：施加失败时动作同样视为已发生，不留给下一步重试
	if (!TryConsumePulse(OutputState, PulseChannel, PulseRequestId))
	{
		return false;
	}
	if (FatigueCost > 0.f)
	{
		OutputState.SyncStateCollection.FindOrAddMutableDataByType<FYanFatigueState>().Accumulate(Channel, FatigueCost, RecoveryPerSecond, bRecoverAfterLanding);
	}

	return Super::ApplyMovementEffect_Async(ApplyEffectParams, OutputState);
}

FInstantMovementEffect* FYanFatigueVelocityEffect::Clone() const
{
	return new FYanFatigueVelocityEffect(*this);
}

void FYanFatigueVelocityEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	SerializeChannels(Ar, Channel, PulseChannel, PulseRequestId);
	Ar << FatigueCost;
	Ar << RecoveryPerSecond;
	Ar << bRecoverAfterLanding;
}

UScriptStruct* FYanFatigueVelocityEffect::GetScriptStruct() const
{
	return FYanFatigueVelocityEffect::StaticStruct();
}

FString FYanFatigueVelocityEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("YanFatigueVelocity[%s] cost %.2f velocity %s"), *Channel.ToString(), FatigueCost, *VelocityOrImpulseToApply.ToCompactString());
}

bool FYanFatigueCostEffect::ApplyMovementEffect_Async(FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)
{
	if (!TryConsumePulse(OutputState, PulseChannel, PulseRequestId))
	{
		return false;
	}
	if (FatigueCost > 0.f)
	{
		OutputState.SyncStateCollection.FindOrAddMutableDataByType<FYanFatigueState>().Accumulate(Channel, FatigueCost, RecoveryPerSecond, bRecoverAfterLanding);
	}
	return true;
}

FInstantMovementEffect* FYanFatigueCostEffect::Clone() const
{
	return new FYanFatigueCostEffect(*this);
}

void FYanFatigueCostEffect::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);

	SerializeChannels(Ar, Channel, PulseChannel, PulseRequestId);
	Ar << FatigueCost;
	Ar << RecoveryPerSecond;
	Ar << bRecoverAfterLanding;
}

UScriptStruct* FYanFatigueCostEffect::GetScriptStruct() const
{
	return FYanFatigueCostEffect::StaticStruct();
}

FString FYanFatigueCostEffect::ToSimpleString() const
{
	return FString::Printf(TEXT("YanFatigueCost[%s] cost %.2f"), *Channel.ToString(), FatigueCost);
}
