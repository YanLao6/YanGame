#pragma once

#include "CoreMinimal.h"
#include "Chaos/ContactModification.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/SimCallbackObject.h"
#include "PhysicsCoreTypes.h"
#include "SukunaSlash/ChaosDebrisTimeDilationCallback.h"

/** 记录刚由同一斩击切开的兄弟集群对及其切面滑离辅助窗口参数（仅在物理线程读写）。 */
struct FChaosSlashSlidePairEntry
{
	int32 LowUniqueIdx = INDEX_NONE;
	int32 HighUniqueIdx = INDEX_NONE;
	Chaos::FVec3 NormalLowToHigh = Chaos::FVec3(0.0, 0.0, 1.0);
	Chaos::FVec3 InitialRelLowToHigh = Chaos::FVec3(0.0, 0.0, 0.0);
	Chaos::FRotation3 InitialRotLow = Chaos::FRotation3::Identity;
	Chaos::FRotation3 InitialRotHigh = Chaos::FRotation3::Identity;
	Chaos::FReal StartSimTime = static_cast<Chaos::FReal>(0.0);
	Chaos::FReal ExpireSimTime = static_cast<Chaos::FReal>(0.0);
	Chaos::FReal SupportNormalMinDot = static_cast<Chaos::FReal>(0.25);
};

/** 物理线程共享切面滑离与反飞天注册表：以 Chaos::FUniqueIdx 建索引，避免持有原始粒子指针悬空。 */
struct FChaosSlashSlidePairRegistry
{
	// 滑离辅助结束后仍保持温和解穿缓冲的时长，避免到期瞬间残留锯齿穿插引发爆冲弹射
	static constexpr Chaos::FReal PostSlideGuardDurationSeconds = static_cast<Chaos::FReal>(6.0);
	// 兄弟集群相对初始姿态旋转超过该余弦阈值（约 31°）或沿法向偏离超限时，退出强行切面法线对齐
	static constexpr Chaos::FReal MinSlideAlignRotDot = static_cast<Chaos::FReal>(0.85);
	static constexpr Chaos::FReal MaxSlideNormalDriftCm = static_cast<Chaos::FReal>(40.0);

	TMap<uint64, FChaosSlashSlidePairEntry> ActivePairs;
	TSet<int32> TrackedDynamicUniqueIndices;
	TWeakPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> TimeDilationRegistry;
	Chaos::FReal MaxPairDepenetrationStepCm = static_cast<Chaos::FReal>(1.2);

	void ExtendActiveWindowsForSlowMotion_Internal(const Chaos::FReal Dt, const Chaos::FReal TimeScale)
	{
		if (ActivePairs.IsEmpty() || TimeScale >= static_cast<Chaos::FReal>(0.999))
		{
			return;
		}

		const Chaos::FReal PausedDt = Dt * FMath::Clamp(static_cast<Chaos::FReal>(1.0) - TimeScale, static_cast<Chaos::FReal>(0.0), static_cast<Chaos::FReal>(1.0));
		if (PausedDt <= static_cast<Chaos::FReal>(0.0))
		{
			return;
		}

		for (TPair<uint64, FChaosSlashSlidePairEntry>& PairEntry : ActivePairs)
		{
			PairEntry.Value.ExpireSimTime += PausedDt;
		}
	}

	static uint64 MakeParticlePairKey(const int32 IdxA, const int32 IdxB)
	{
		const uint32 Low = static_cast<uint32>(FMath::Min(IdxA, IdxB));
		const uint32 High = static_cast<uint32>(FMath::Max(IdxA, IdxB));
		return (static_cast<uint64>(Low) << 32) | static_cast<uint64>(High);
	}

	void SetMaxPairDepenetrationStep_Internal(const Chaos::FReal InStepCm)
	{
		MaxPairDepenetrationStepCm = FMath::Max(InStepCm, static_cast<Chaos::FReal>(0.2));
	}

	void RegisterTrackedDynamicParticle_Internal(const int32 UniqueIdx)
	{
		if (UniqueIdx != INDEX_NONE)
		{
			TrackedDynamicUniqueIndices.Add(UniqueIdx);
		}
	}

	void RemoveEntriesForParticle_Internal(const int32 UniqueIdx)
	{
		if (UniqueIdx == INDEX_NONE)
		{
			return;
		}

		TrackedDynamicUniqueIndices.Remove(UniqueIdx);
		if (ActivePairs.IsEmpty())
		{
			return;
		}

		for (auto It = ActivePairs.CreateIterator(); It; ++It)
		{
			if (It.Value().LowUniqueIdx == UniqueIdx || It.Value().HighUniqueIdx == UniqueIdx)
			{
				It.RemoveCurrent();
			}
		}
	}

	void RegisterSplitSiblings_Internal(
		const TArray<Chaos::FPBDRigidClusteredParticleHandle*>& TopLevelSiblings,
		const int32 DisabledParentUniqueIdx,
		const FVector& PlaneOrigin,
		const FVector& SafeNormal,
		const Chaos::FReal CurrentSimTime,
		const Chaos::FReal AssistDuration,
		const Chaos::FReal SupportNormalMinDot)
	{
		RemoveEntriesForParticle_Internal(DisabledParentUniqueIdx);

		for (const Chaos::FPBDRigidClusteredParticleHandle* Handle : TopLevelSiblings)
		{
			if (Handle != nullptr && Handle->UniqueIdx().IsValid() && Handle->IsDynamic())
			{
				TrackedDynamicUniqueIndices.Add(Handle->UniqueIdx().Idx);
			}
		}

		if (AssistDuration <= static_cast<Chaos::FReal>(0.0) || TopLevelSiblings.Num() < 2)
		{
			return;
		}

		const Chaos::FReal ClampedMinDot = FMath::Clamp(SupportNormalMinDot, static_cast<Chaos::FReal>(0.0), static_cast<Chaos::FReal>(0.95));
		const Chaos::FReal ExpireTime = CurrentSimTime + AssistDuration;

		for (int32 IndexA = 0; IndexA < TopLevelSiblings.Num(); ++IndexA)
		{
			const Chaos::FPBDRigidClusteredParticleHandle* HandleA = TopLevelSiblings[IndexA];
			if (HandleA == nullptr || !HandleA->UniqueIdx().IsValid())
			{
				continue;
			}
			const bool bDynamicA = HandleA->IsDynamic();
			const int32 UniqueIdxA = HandleA->UniqueIdx().Idx;
			const FVector PosA(HandleA->GetX());
			const double SideA = FVector::DotProduct(PosA - PlaneOrigin, SafeNormal);

			for (int32 IndexB = IndexA + 1; IndexB < TopLevelSiblings.Num(); ++IndexB)
			{
				const Chaos::FPBDRigidClusteredParticleHandle* HandleB = TopLevelSiblings[IndexB];
				if (HandleB == nullptr || !HandleB->UniqueIdx().IsValid())
				{
					continue;
				}
				if (!bDynamicA && !HandleB->IsDynamic())
				{
					continue;
				}

				const int32 UniqueIdxB = HandleB->UniqueIdx().Idx;
				if (UniqueIdxA == UniqueIdxB)
				{
					continue;
				}

				const FVector PosB(HandleB->GetX());
				const double SideB = FVector::DotProduct(PosB - PlaneOrigin, SafeNormal);
				const FVector NormalAtoB = (SideB >= SideA) ? SafeNormal : -SafeNormal;
				const bool bAIsLow = (UniqueIdxA < UniqueIdxB);

				FChaosSlashSlidePairEntry Entry;
				Entry.LowUniqueIdx = bAIsLow ? UniqueIdxA : UniqueIdxB;
				Entry.HighUniqueIdx = bAIsLow ? UniqueIdxB : UniqueIdxA;
				Entry.NormalLowToHigh = Chaos::FVec3(bAIsLow ? NormalAtoB : -NormalAtoB);
				Entry.InitialRelLowToHigh = bAIsLow ? (HandleB->GetX() - HandleA->GetX()) : (HandleA->GetX() - HandleB->GetX());
				Entry.InitialRotLow = bAIsLow ? HandleA->GetR() : HandleB->GetR();
				Entry.InitialRotHigh = bAIsLow ? HandleB->GetR() : HandleA->GetR();
				Entry.StartSimTime = CurrentSimTime;
				Entry.ExpireSimTime = ExpireTime;
				Entry.SupportNormalMinDot = ClampedMinDot;

				ActivePairs.Add(MakeParticlePairKey(UniqueIdxA, UniqueIdxB), Entry);
			}
		}
	}

	void PruneExpired_Internal(const Chaos::FReal CurrentSimTime)
	{
		if (ActivePairs.IsEmpty())
		{
			return;
		}

		for (auto It = ActivePairs.CreateIterator(); It; ++It)
		{
			if (CurrentSimTime > (It.Value().ExpireSimTime + PostSlideGuardDurationSeconds))
			{
				It.RemoveCurrent();
			}
		}
	}
};

/**
 * 宿傩单面断连专用的 Chaos 物理线程接触修改回调。
 *
 * 兼具两级物理稳定机制：
 * 1. 刚分裂兄弟对的贴合滑离辅助：仅在相对旋转与法向漂移仍贴合切面时禁用侧向 Voronoi 凸齿、对齐承托法线并关闭摩擦；
 * 2. 全周期反飞天护栏：滑离窗口结束后、倾倒侧撞时、以及任意两块切割大块互撞时，强制低弹性并钳制单物理步最大穿透推开距离，
 *    彻底杜绝多面体凸齿深嵌导致的瞬间弹射飞天。
 */
class FChaosSlashSlideContactModifier final
	: public Chaos::TSimCallbackObject<
		Chaos::FSimCallbackNoInput,
		Chaos::FSimCallbackNoOutput,
		Chaos::ESimCallbackOptions::ContactModification>
{
public:
	explicit FChaosSlashSlideContactModifier(TSharedRef<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> InRegistry)
		: Registry(MoveTemp(InRegistry))
	{
	}

private:
	// 对任意存在深穿透风险的切割大块接触对施加低弹性 + 单步温和解穿护栏
	static void ApplyAntiLaunchGuard(
		Chaos::FContactPairModifier& Pair,
		const Chaos::FReal MaxDepenetrationStep)
	{
		Pair.ModifyRestitution(static_cast<Chaos::FReal>(0.02));
		const int32 NumContacts = Pair.GetNumContacts();
		for (int32 ContactIdx = 0; ContactIdx < NumContacts; ++ContactIdx)
		{
			if (Pair.IsContactPointDisabled(ContactIdx))
			{
				continue;
			}

			const Chaos::FReal Phi = Pair.GetSeparation(ContactIdx);
			if (Phi < -MaxDepenetrationStep)
			{
				const Chaos::FReal ClampedTargetPhi = FMath::Min(
					static_cast<Chaos::FReal>(0.0),
					Phi + MaxDepenetrationStep);
				Pair.ModifyTargetSeparation(ClampedTargetPhi, ContactIdx);
			}
		}
	}

	//~Begin ISimCallbackObject Interface
	virtual void OnContactModification_Internal(Chaos::FCollisionContactModifier& Modifier) override
	{
		if (Registry->ActivePairs.IsEmpty() && Registry->TrackedDynamicUniqueIndices.IsEmpty())
		{
			return;
		}

		const Chaos::FPhysicsSolverBase* OwnerSolver = GetSolver();
		const Chaos::FReal SimTime = (OwnerSolver != nullptr) ? OwnerSolver->GetSolverTime() : GetSimTime_Internal();
		const Chaos::FReal RawDt = (OwnerSolver != nullptr) ? OwnerSolver->GetLastDt() : GetDeltaTime_Internal();
		const Chaos::FReal Dt = FMath::Max(RawDt, static_cast<Chaos::FReal>(UE_SMALL_NUMBER));
		if (TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> DilationReg = Registry->TimeDilationRegistry.Pin())
		{
			const Chaos::FReal CurrentTimeScale = static_cast<Chaos::FReal>(DilationReg->EvaluateGlobalTimeScale_Internal(static_cast<double>(SimTime)));
			Registry->ExtendActiveWindowsForSlowMotion_Internal(Dt, CurrentTimeScale);
		}
		Registry->PruneExpired_Internal(SimTime);
		if (Registry->ActivePairs.IsEmpty() && Registry->TrackedDynamicUniqueIndices.IsEmpty())
		{
			return;
		}
		const Chaos::FReal SlideStepCorrection = FMath::Max(
			static_cast<Chaos::FReal>(0.35),
			static_cast<Chaos::FReal>(1.25 * 980.0) * Dt * Dt);
		const Chaos::FReal SafeAntiLaunchStep = FMath::Max(
			Registry->MaxPairDepenetrationStepCm,
			static_cast<Chaos::FReal>(0.2));

		for (Chaos::FContactPairModifier& Pair : Modifier)
		{
			const Chaos::TVec2<Chaos::FGeometryParticleHandle*> Particles = Pair.GetParticlePair();
			if (Particles[0] == nullptr || Particles[1] == nullptr)
			{
				continue;
			}

			const Chaos::FUniqueIdx UniqueIdx0 = Particles[0]->UniqueIdx();
			const Chaos::FUniqueIdx UniqueIdx1 = Particles[1]->UniqueIdx();
			if (!UniqueIdx0.IsValid() || !UniqueIdx1.IsValid())
			{
				continue;
			}

			const FChaosSlashSlidePairEntry* Entry = Registry->ActivePairs.Find(
				FChaosSlashSlidePairRegistry::MakeParticlePairKey(UniqueIdx0.Idx, UniqueIdx1.Idx));
			if (Entry != nullptr && SimTime >= (Entry->StartSimTime - static_cast<Chaos::FReal>(UE_SMALL_NUMBER)))
			{
				const bool bInSlideWindow = (SimTime <= Entry->ExpireSimTime);
				bool bStillAlignedOnCutPlane = false;
				if (bInSlideWindow)
				{
					const bool bP0IsLow = (UniqueIdx0.Idx == Entry->LowUniqueIdx);
					const Chaos::FGeometryParticleHandle* LowHandle = bP0IsLow ? Particles[0] : Particles[1];
					const Chaos::FGeometryParticleHandle* HighHandle = bP0IsLow ? Particles[1] : Particles[0];

					const Chaos::FReal LowRotDot = FMath::Abs(Chaos::FRotation3::DotProduct(LowHandle->GetR(), Entry->InitialRotLow));
					const Chaos::FReal HighRotDot = FMath::Abs(Chaos::FRotation3::DotProduct(HighHandle->GetR(), Entry->InitialRotHigh));
					const Chaos::FVec3 CurrentRel = HighHandle->GetX() - LowHandle->GetX();
					const Chaos::FReal NormalDrift = FMath::Abs(Chaos::FVec3::DotProduct(
						CurrentRel - Entry->InitialRelLowToHigh,
						Entry->NormalLowToHigh));

					bStillAlignedOnCutPlane = (LowRotDot >= FChaosSlashSlidePairRegistry::MinSlideAlignRotDot)
						&& (HighRotDot >= FChaosSlashSlidePairRegistry::MinSlideAlignRotDot)
						&& (NormalDrift <= FChaosSlashSlidePairRegistry::MaxSlideNormalDriftCm);
				}

				if (bStillAlignedOnCutPlane)
				{
					// Chaos 约束法线始终由 Particles[1] 指向 Particles[0]
					const Chaos::FVec3 DesiredNormal = (UniqueIdx0.Idx == Entry->HighUniqueIdx)
						? Entry->NormalLowToHigh
						: -Entry->NormalLowToHigh;

					Pair.ModifyStaticFriction(static_cast<Chaos::FReal>(0.0));
					Pair.ModifyDynamicFriction(static_cast<Chaos::FReal>(0.0));
					Pair.ModifyRestitution(static_cast<Chaos::FReal>(0.0));

					const int32 NumContacts = Pair.GetNumContacts();
					int32 ActiveSupportContacts = 0;

					for (int32 ContactIdx = 0; ContactIdx < NumContacts; ++ContactIdx)
					{
						if (Pair.IsContactPointDisabled(ContactIdx))
						{
							continue;
						}

						const Chaos::FVec3 RawNormal = Pair.GetWorldNormal(ContactIdx);
						const Chaos::FReal AlignDot = Chaos::FVec3::DotProduct(RawNormal, DesiredNormal);
						if (AlignDot < Entry->SupportNormalMinDot)
						{
							Pair.SetContactPointDisabled(ContactIdx);
							continue;
						}

						Pair.ModifyWorldNormal(DesiredNormal, ContactIdx);
						Pair.ModifyEnableFriction(false, ContactIdx);

						const Chaos::FReal RecomputedPhi = Pair.GetSeparation(ContactIdx);
						if (RecomputedPhi < static_cast<Chaos::FReal>(0.0))
						{
							const Chaos::FReal ClampedTargetPhi = FMath::Min(
								static_cast<Chaos::FReal>(0.0),
								RecomputedPhi + SlideStepCorrection);
							Pair.ModifyTargetSeparation(ClampedTargetPhi, ContactIdx);
						}

						++ActiveSupportContacts;
					}

					if (ActiveSupportContacts == 0)
					{
						Pair.Disable();
					}
					continue;
				}

				// 滑离窗口结束或已倾倒偏离切面：平滑降级为反飞天温和解穿护栏，杜绝残留锯齿穿插爆冲
				ApplyAntiLaunchGuard(Pair, SafeAntiLaunchStep);
				continue;
			}

			// 任意两块受控动态切割大块之间的互撞均启用低弹性与温和解穿，杜绝凸齿挤压飞天
			if (Registry->TrackedDynamicUniqueIndices.Contains(UniqueIdx0.Idx)
				&& Registry->TrackedDynamicUniqueIndices.Contains(UniqueIdx1.Idx))
			{
				ApplyAntiLaunchGuard(Pair, SafeAntiLaunchStep);
			}
		}
	}
	//~End ISimCallbackObject Interface

	TSharedRef<FChaosSlashSlidePairRegistry, ESPMode::ThreadSafe> Registry;
};
