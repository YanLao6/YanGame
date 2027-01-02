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

bool FChaosDebrisTimeDilationState::AffectsWorldLocation(const FVector& WorldLocation) const
{
	if (RadiusCm <= 0.0f)
	{
		return true;
	}

	const double RadiusSq = FMath::Square(static_cast<double>(RadiusCm));
	return FVector::DistSquared(WorldLocation, FVector(Origin)) <= RadiusSq;
}

float FChaosDebrisTimeDilationState::EvaluateEffectiveScaleAtTime(
	const double CurrentServerTime,
	const double ParticleSpawnServerTime) const
{
	const float ClampedTarget = FMath::Clamp(TargetTimeScale, 0.0f, 1.0f);
	const float SafeEaseOut = FMath::Max(EaseOutDuration, 0.0f);

	// 提前手动关闭（bActive == false）时，若设置了缓出时长则从 ServerEndTime 开始平滑恢复到 1.0
	if (!bActive)
	{
		if (SafeEaseOut > UE_SMALL_NUMBER && ServerEndTime > 0.0 && CurrentServerTime >= ServerEndTime)
		{
			const double OutElapsed = CurrentServerTime - ServerEndTime;
			if (OutElapsed < static_cast<double>(SafeEaseOut))
			{
				const float Alpha = FMath::Clamp(static_cast<float>(OutElapsed / static_cast<double>(SafeEaseOut)), 0.0f, 1.0f);
				return FMath::Lerp(ClampedTarget, 1.0f, Alpha);
			}
		}
		return 1.0f;
	}

	if (CurrentServerTime < ServerStartTime)
	{
		return 1.0f;
	}

	// 自动持续时间到期后的缓出或瞬间恢复
	if (ServerEndTime > 0.0 && CurrentServerTime >= ServerEndTime)
	{
		if (SafeEaseOut <= UE_SMALL_NUMBER)
		{
			return 1.0f;
		}
		const double OutElapsed = CurrentServerTime - ServerEndTime;
		if (OutElapsed >= static_cast<double>(SafeEaseOut))
		{
			return 1.0f;
		}
		const float OutAlpha = FMath::Clamp(static_cast<float>(OutElapsed / static_cast<double>(SafeEaseOut)), 0.0f, 1.0f);
		return FMath::Lerp(ClampedTarget, 1.0f, OutAlpha);
	}

	// 对在慢动作开启后新切出的碎块，保留短暂正常滑出窗口以显现清晰切缝后再进入慢动作
	double EffectiveEntryTime = ServerStartTime;
	if (ParticleSpawnServerTime > ServerStartTime)
	{
		EffectiveEntryTime = ParticleSpawnServerTime + static_cast<double>(FMath::Max(PostCutDelaySeconds, 0.0f));
	}

	if (CurrentServerTime < EffectiveEntryTime)
	{
		return 1.0f;
	}

	const float SafeEaseIn = FMath::Max(EaseInDuration, 0.0f);
	if (SafeEaseIn <= UE_SMALL_NUMBER)
	{
		return ClampedTarget;
	}

	const double InElapsed = CurrentServerTime - EffectiveEntryTime;
	const float InAlpha = FMath::Clamp(static_cast<float>(InElapsed / static_cast<double>(SafeEaseIn)), 0.0f, 1.0f);
	return FMath::Lerp(1.0f, ClampedTarget, InAlpha);
}

bool FChaosDebrisTimeDilationState::IsEffectivelyActiveAtTime(const double CurrentServerTime) const
{
	const float ClampedTarget = FMath::Clamp(TargetTimeScale, 0.0f, 1.0f);
	if (ClampedTarget >= (1.0f - UE_KINDA_SMALL_NUMBER))
	{
		return false;
	}

	const double SafeEaseOut = static_cast<double>(FMath::Max(EaseOutDuration, 0.0f));
	if (bActive)
	{
		if (ServerEndTime <= 0.0)
		{
			return true;
		}
		return CurrentServerTime < (ServerEndTime + SafeEaseOut);
	}

	if (SafeEaseOut > static_cast<double>(UE_SMALL_NUMBER) && ServerEndTime > 0.0)
	{
		return (CurrentServerTime >= ServerEndTime) && (CurrentServerTime < (ServerEndTime + SafeEaseOut));
	}

	return false;
}
