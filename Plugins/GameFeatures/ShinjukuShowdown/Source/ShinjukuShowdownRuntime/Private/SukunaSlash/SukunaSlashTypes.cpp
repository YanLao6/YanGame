#include "SukunaSlash/SukunaSlashTypes.h"

#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/SlashScarManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SukunaSlashTypes)

void FSlashScarEventRecord::PostReplicatedAdd(const FSlashScarLog& InArraySerializer)
{
	if (ASlashScarManager* Manager = InArraySerializer.OwnerManager.Get())
	{
		Manager->NotifyScarLogUpdated();
	}
}

void FSlashScarEventRecord::PostReplicatedChange(const FSlashScarLog& InArraySerializer)
{
	if (ASlashScarManager* Manager = InArraySerializer.OwnerManager.Get())
	{
		Manager->NotifyScarLogUpdated();
	}
}

uint32 FChaosConnectionCutRecord::PackEdgePair(const int32 TransformIdxA, const int32 TransformIdxB)
{
	const uint32 Low = static_cast<uint32>(FMath::Clamp(FMath::Min(TransformIdxA, TransformIdxB), 0, 0xFFFF));
	const uint32 High = static_cast<uint32>(FMath::Clamp(FMath::Max(TransformIdxA, TransformIdxB), 0, 0xFFFF));
	return (Low << 16) | High;
}

void FChaosConnectionCutRecord::UnpackEdgePair(const uint32 PackedPair, int32& OutTransformIdxA, int32& OutTransformIdxB)
{
	OutTransformIdxA = static_cast<int32>((PackedPair >> 16) & 0xFFFFu);
	OutTransformIdxB = static_cast<int32>(PackedPair & 0xFFFFu);
}

void FChaosConnectionCutRecord::PostReplicatedAdd(const FChaosConnectionCutLog& InArraySerializer)
{
	if (AChaosDestructibleActor* Actor = InArraySerializer.OwnerActor.Get())
	{
		Actor->NotifyConnectionCutLogUpdated();
	}
}

void FChaosConnectionCutRecord::PostReplicatedChange(const FChaosConnectionCutLog& InArraySerializer)
{
	if (AChaosDestructibleActor* Actor = InArraySerializer.OwnerActor.Get())
	{
		Actor->NotifyConnectionCutLogUpdated();
	}
}
