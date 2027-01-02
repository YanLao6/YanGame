#pragma once

#include "CoreMinimal.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/SimCallbackObject.h"
#include "PBDRigidsSolver.h"
#include "SukunaSlash/SukunaSlashTypes.h"

/** 单个受时间暂停/慢动作控制的动态碎块粒子状态（仅在物理线程读写）。 */
struct FChaosTrackedDebrisTimeState
{
	Chaos::FVec3 RealLinearVelocity = Chaos::FVec3(0.0);
	Chaos::FVec3 RealAngularVelocity = Chaos::FVec3(0.0);
	Chaos::FVec3 LastWrittenChaosLinearVelocity = Chaos::FVec3(0.0);
	Chaos::FVec3 LastWrittenChaosAngularVelocity = Chaos::FVec3(0.0);
	Chaos::FReal SavedLinearDrag = static_cast<Chaos::FReal>(0.0);
	Chaos::FReal SavedAngularDrag = static_cast<Chaos::FReal>(0.0);
	Chaos::FRealSingle SavedSleepThresholdMultiplier = 1.0f;
	double SpawnServerTime = -1.0;
	float LastAppliedScale = 1.0f;
	bool bIsDilated = false;
	bool bWasGravityEnabled = true;
	bool bHasExplicitInitialVelocity = false;
	bool bHasBeenSeenInSolver = false;
};

/**
 * 物理线程共享的碎块时间暂停/慢动作状态注册表。
 *
 * 所有成员仅在 Chaos 物理线程（SimCallback 与 EnqueueCommandImmediate）读写，
 * 使用 Chaos::FUniqueIdx 建索引并结合 NonDisabledDynamicView 遍历，杜绝原始粒子指针悬空。
 */
struct FChaosDebrisTimeDilationRegistry
{
	FChaosDebrisTimeDilationState ActiveState;
	TMap<int32, FChaosTrackedDebrisTimeState> TrackedParticles;
	double AnchorServerTime = 0.0;
	double AnchorSolverTime = 0.0;
	bool bHasClockAnchor = false;

	void SetState_Internal(
		const FChaosDebrisTimeDilationState& NewState,
		const double CurrentServerTime,
		const double CurrentSolverTime)
	{
		ActiveState = NewState;
		AnchorServerTime = CurrentServerTime;
		AnchorSolverTime = CurrentSolverTime;
		bHasClockAnchor = true;
	}

	double EstimateServerTime_Internal(const double CurrentSolverTime) const
	{
		if (!bHasClockAnchor)
		{
			return CurrentSolverTime;
		}
		return AnchorServerTime + FMath::Max(CurrentSolverTime - AnchorSolverTime, 0.0);
	}

	float EvaluateGlobalTimeScale_Internal(const double CurrentSolverTime) const
	{
		return ActiveState.EvaluateEffectiveScaleAtTime(EstimateServerTime_Internal(CurrentSolverTime), -1.0);
	}

	bool ConsumeParentTimeState_Internal(
		const int32 ParentUniqueIdx,
		FChaosTrackedDebrisTimeState& OutParentState)
	{
		if (ParentUniqueIdx == INDEX_NONE)
		{
			return false;
		}

		FChaosTrackedDebrisTimeState Existing;
		if (!TrackedParticles.RemoveAndCopyValue(ParentUniqueIdx, Existing))
		{
			return false;
		}

		if (Existing.bIsDilated)
		{
			OutParentState = Existing;
			return true;
		}

		return false;
	}

	void RegisterDetachedParticle_Internal(
		const int32 UniqueIdx,
		const FVector& InitialRealLinearVelocity,
		const FVector& InitialRealAngularVelocity,
		const double SpawnServerTime,
		const bool bHasExplicitVelocity)
	{
		if (UniqueIdx == INDEX_NONE)
		{
			return;
		}

		FChaosTrackedDebrisTimeState& Entry = TrackedParticles.FindOrAdd(UniqueIdx);
		Entry.RealLinearVelocity = Chaos::FVec3(InitialRealLinearVelocity);
		Entry.RealAngularVelocity = Chaos::FVec3(InitialRealAngularVelocity);
		Entry.SpawnServerTime = SpawnServerTime;
		Entry.bHasExplicitInitialVelocity = bHasExplicitVelocity;
		Entry.bHasBeenSeenInSolver = false;
	}

	void ApplyImpulseToParticle_Internal(
		const int32 UniqueIdx,
		const FVector& DeltaLinearVelocity,
		const double MaxLinearSpeed,
		const double CurrentServerTime)
	{
		if (UniqueIdx == INDEX_NONE)
		{
			return;
		}

		if (FChaosTrackedDebrisTimeState* Existing = TrackedParticles.Find(UniqueIdx))
		{
			FVector UpdatedV = FVector(Existing->RealLinearVelocity) + DeltaLinearVelocity;
			if (MaxLinearSpeed > 0.0 && UpdatedV.SizeSquared() > FMath::Square(MaxLinearSpeed))
			{
				UpdatedV = UpdatedV.GetSafeNormal() * MaxLinearSpeed;
			}
			Existing->RealLinearVelocity = Chaos::FVec3(UpdatedV);
			Existing->bHasExplicitInitialVelocity = true;
			return;
		}

		FChaosTrackedDebrisTimeState& NewEntry = TrackedParticles.Add(UniqueIdx);
		FVector ClampedV = DeltaLinearVelocity;
		if (MaxLinearSpeed > 0.0 && ClampedV.SizeSquared() > FMath::Square(MaxLinearSpeed))
		{
			ClampedV = ClampedV.GetSafeNormal() * MaxLinearSpeed;
		}
		NewEntry.RealLinearVelocity = Chaos::FVec3(ClampedV);
		NewEntry.SpawnServerTime = CurrentServerTime;
		NewEntry.bHasExplicitInitialVelocity = true;
	}

	void UnregisterParticle_Internal(const int32 UniqueIdx)
	{
		if (UniqueIdx != INDEX_NONE)
		{
			TrackedParticles.Remove(UniqueIdx);
		}
	}
};

/**
 * 宿傩碎块局部时间暂停/慢动作的 Chaos 物理线程回调。
 *
 * 在不改变世界全局 TimeDilation（不影响玩家移动、技能释放与联机预测）的前提下：
 * - OnPreSimulate_Internal：按碎块所处时间倍率关闭原生重力与空气阻尼，改为按等效步长 Dt * Scale 推进逻辑真实速度，
 *   再将缩放速度写入 Chaos 积分器并抑制误休眠；
 * - OnPostSolve_Internal：将慢动作期间的静态面碰撞结果安全折算回逻辑真实速度，避免贴地积攒假重力穿模；
 * - 解除或到期瞬间自动写回完整逻辑速度、恢复重力并强制唤醒全部悬空碎块。
 */
class FChaosDebrisTimeDilationCallback final
	: public Chaos::TSimCallbackObject<
		Chaos::FSimCallbackNoInput,
		Chaos::FSimCallbackNoOutput,
		Chaos::ESimCallbackOptions::Presimulate | Chaos::ESimCallbackOptions::PostSolve>
{
public:
	explicit FChaosDebrisTimeDilationCallback(TSharedRef<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> InRegistry)
		: Registry(MoveTemp(InRegistry))
	{
	}

private:
	static Chaos::FVec3 ClampSpeedVector(const Chaos::FVec3& Vec, const Chaos::FReal MaxSpeedSq)
	{
		if (MaxSpeedSq <= static_cast<Chaos::FReal>(0.0) || MaxSpeedSq >= static_cast<Chaos::FReal>(1.0e20))
		{
			return Vec;
		}
		const Chaos::FReal CurrentSq = Vec.SizeSquared();
		if (CurrentSq > MaxSpeedSq && CurrentSq > static_cast<Chaos::FReal>(UE_SMALL_NUMBER))
		{
			return Vec * FMath::Sqrt(MaxSpeedSq / CurrentSq);
		}
		return Vec;
	}

	//~Begin ISimCallbackObject Interface
	virtual void OnPreSimulate_Internal() override
	{
		if (Registry->TrackedParticles.IsEmpty())
		{
			return;
		}

		Chaos::FPBDRigidsSolver* PBDSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
		if (PBDSolver == nullptr)
		{
			return;
		}

		Chaos::FPBDRigidsEvolution* Evolution = PBDSolver->GetEvolution();
		if (Evolution == nullptr)
		{
			return;
		}

		const Chaos::FReal RawDt = GetDeltaTime_Internal();
		const Chaos::FReal Dt = (RawDt > static_cast<Chaos::FReal>(UE_SMALL_NUMBER))
			? RawDt
			: FMath::Max(PBDSolver->GetLastDt(), static_cast<Chaos::FReal>(UE_SMALL_NUMBER));
		const double SolverTime = static_cast<double>(PBDSolver->GetSolverTime());
		const double CurrentServerTime = Registry->EstimateServerTime_Internal(SolverTime);

		TArray<Chaos::FPBDRigidParticleHandle*, TInlineAllocator<32>> ParticlesToWake;
		TSet<int32> SeenActiveUniqueIndices;
		SeenActiveUniqueIndices.Reserve(Registry->TrackedParticles.Num());

		Chaos::FPBDRigidsSOAs& Particles = Evolution->GetParticles();
		const Chaos::FPerParticleGravity& GravityForces = Evolution->GetGravityForces();

		for (Chaos::FTransientPBDRigidParticleHandle& Rigid : Particles.GetNonDisabledDynamicView())
		{
			const Chaos::FUniqueIdx UniqueIdx = Rigid.UniqueIdx();
			if (!UniqueIdx.IsValid())
			{
				continue;
			}

			FChaosTrackedDebrisTimeState* Entry = Registry->TrackedParticles.Find(UniqueIdx.Idx);
			if (Entry == nullptr)
			{
				continue;
			}

			Entry->bHasBeenSeenInSolver = true;
			SeenActiveUniqueIndices.Add(UniqueIdx.Idx);

			const FVector WorldPos(Rigid.GetX());
			const bool bInRegion = Registry->ActiveState.AffectsWorldLocation(WorldPos);
			const float EffectiveScale = bInRegion
				? Registry->ActiveState.EvaluateEffectiveScaleAtTime(CurrentServerTime, Entry->SpawnServerTime)
				: 1.0f;

			if (EffectiveScale < (1.0f - UE_KINDA_SMALL_NUMBER))
			{
				if (!Entry->bIsDilated)
				{
					if (!Entry->bHasExplicitInitialVelocity)
					{
						Entry->RealLinearVelocity = Rigid.GetV();
						Entry->RealAngularVelocity = Rigid.GetW();
					}
					Entry->bHasExplicitInitialVelocity = false;
					Entry->bWasGravityEnabled = Rigid.GravityEnabled();
					Entry->SavedLinearDrag = Rigid.LinearEtherDrag();
					Entry->SavedAngularDrag = Rigid.AngularEtherDrag();
					Entry->SavedSleepThresholdMultiplier = Rigid.SleepThresholdMultiplier();

					Rigid.SetGravityEnabled(false);
					Rigid.SetLinearEtherDrag(static_cast<Chaos::FReal>(0.0));
					Rigid.SetAngularEtherDrag(static_cast<Chaos::FReal>(0.0));
					Rigid.SetSleepThresholdMultiplier(0.0f);
					Entry->bIsDilated = true;
				}
				else if (Entry->bHasExplicitInitialVelocity)
				{
					Entry->bHasExplicitInitialVelocity = false;
				}

				const Chaos::FReal ScaleReal = static_cast<Chaos::FReal>(EffectiveScale);
				const Chaos::FReal EffectiveDt = Dt * ScaleReal;

				if (EffectiveDt > static_cast<Chaos::FReal>(0.0))
				{
					if (Entry->bWasGravityEnabled)
					{
						const Chaos::FVec3 GravityAccel = GravityForces.GetAcceleration(Rigid.GravityGroupIndex());
						Entry->RealLinearVelocity += GravityAccel * EffectiveDt;
					}

					const Chaos::FReal LinDamp = FMath::Clamp(
						static_cast<Chaos::FReal>(1.0) - Entry->SavedLinearDrag * EffectiveDt,
						static_cast<Chaos::FReal>(0.0),
						static_cast<Chaos::FReal>(1.0));
					const Chaos::FReal AngDamp = FMath::Clamp(
						static_cast<Chaos::FReal>(1.0) - Entry->SavedAngularDrag * EffectiveDt,
						static_cast<Chaos::FReal>(0.0),
						static_cast<Chaos::FReal>(1.0));

					Entry->RealLinearVelocity = ClampSpeedVector(Entry->RealLinearVelocity * LinDamp, Rigid.MaxLinearSpeedSq());
					Entry->RealAngularVelocity = ClampSpeedVector(Entry->RealAngularVelocity * AngDamp, Rigid.MaxAngularSpeedSq());
				}

				const Chaos::FVec3 ScaledV = Entry->RealLinearVelocity * ScaleReal;
				const Chaos::FVec3 ScaledW = Entry->RealAngularVelocity * ScaleReal;
				Rigid.SetV(ScaledV);
				Rigid.SetW(ScaledW);
				Entry->LastWrittenChaosLinearVelocity = ScaledV;
				Entry->LastWrittenChaosAngularVelocity = ScaledW;
				Entry->LastAppliedScale = EffectiveScale;

				if (Rigid.IsSleeping())
				{
					ParticlesToWake.Add(Rigid.Handle());
				}
			}
			else if (Entry->bIsDilated)
			{
				Rigid.SetV(ClampSpeedVector(Entry->RealLinearVelocity, Rigid.MaxLinearSpeedSq()));
				Rigid.SetW(ClampSpeedVector(Entry->RealAngularVelocity, Rigid.MaxAngularSpeedSq()));
				Rigid.SetGravityEnabled(Entry->bWasGravityEnabled);
				Rigid.SetLinearEtherDrag(Entry->SavedLinearDrag);
				Rigid.SetAngularEtherDrag(Entry->SavedAngularDrag);
				Rigid.SetSleepThresholdMultiplier(Entry->SavedSleepThresholdMultiplier);

				Entry->bIsDilated = false;
				Entry->bHasExplicitInitialVelocity = false;
				Entry->LastAppliedScale = 1.0f;
				ParticlesToWake.Add(Rigid.Handle());
			}
			else
			{
				Entry->RealLinearVelocity = Rigid.GetV();
				Entry->RealAngularVelocity = Rigid.GetW();
				Entry->bHasExplicitInitialVelocity = false;
				Entry->LastAppliedScale = 1.0f;
			}
		}

		for (Chaos::FPBDRigidParticleHandle* HandleToWake : ParticlesToWake)
		{
			if (HandleToWake != nullptr && !HandleToWake->Disabled())
			{
				Evolution->WakeParticle(HandleToWake);
			}
		}

		// 自动回收已被销毁或禁用的过期碎块追踪记录
		for (auto It = Registry->TrackedParticles.CreateIterator(); It; ++It)
		{
			if (It.Value().bHasBeenSeenInSolver && !SeenActiveUniqueIndices.Contains(It.Key()))
			{
				It.RemoveCurrent();
			}
		}
	}

	virtual void OnPostSolve_Internal() override
	{
		if (Registry->TrackedParticles.IsEmpty())
		{
			return;
		}

		Chaos::FPBDRigidsSolver* PBDSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
		if (PBDSolver == nullptr)
		{
			return;
		}

		Chaos::FPBDRigidsEvolution* Evolution = PBDSolver->GetEvolution();
		if (Evolution == nullptr)
		{
			return;
		}

		constexpr Chaos::FReal MinInvertibleScale = static_cast<Chaos::FReal>(0.002);
		constexpr Chaos::FReal ContactVelocityChangeSqThreshold = static_cast<Chaos::FReal>(1.0);
		constexpr Chaos::FReal ContactAngularChangeSqThreshold = static_cast<Chaos::FReal>(0.01);

		for (Chaos::FTransientPBDRigidParticleHandle& Rigid : Evolution->GetParticles().GetNonDisabledDynamicView())
		{
			const Chaos::FUniqueIdx UniqueIdx = Rigid.UniqueIdx();
			if (!UniqueIdx.IsValid())
			{
				continue;
			}

			FChaosTrackedDebrisTimeState* Entry = Registry->TrackedParticles.Find(UniqueIdx.Idx);
			if (Entry == nullptr || !Entry->bIsDilated)
			{
				continue;
			}

			const Chaos::FReal ScaleReal = static_cast<Chaos::FReal>(Entry->LastAppliedScale);
			if (ScaleReal <= MinInvertibleScale)
			{
				// 绝对时停（Scale ≈ 0）：冻结碎块渲染速度，但保留逻辑真实速度待解除时一并释放
				Rigid.SetV(Chaos::FVec3(0.0));
				Rigid.SetW(Chaos::FVec3(0.0));
				continue;
			}

			const Chaos::FVec3 SolvedV = Rigid.GetV();
			const Chaos::FVec3 SolvedW = Rigid.GetW();

			if ((SolvedV - Entry->LastWrittenChaosLinearVelocity).SizeSquared() > ContactVelocityChangeSqThreshold)
			{
				Entry->RealLinearVelocity = ClampSpeedVector(SolvedV / ScaleReal, Rigid.MaxLinearSpeedSq());
			}

			if ((SolvedW - Entry->LastWrittenChaosAngularVelocity).SizeSquared() > ContactAngularChangeSqThreshold)
			{
				Entry->RealAngularVelocity = ClampSpeedVector(SolvedW / ScaleReal, Rigid.MaxAngularSpeedSq());
			}
		}
	}
	//~End ISimCallbackObject Interface

	TSharedRef<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> Registry;
};
