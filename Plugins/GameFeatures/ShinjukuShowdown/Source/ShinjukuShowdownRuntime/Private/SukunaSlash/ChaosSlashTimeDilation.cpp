#include "SukunaSlash/ChaosSlashDestructionSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "NiagaraComponent.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "SukunaSlash/ChaosDebrisTimeDilationCallback.h"
#include "SukunaSlash/ChaosDestructibleActor.h"
#include "SukunaSlash/ChaosDestructionProfile.h"
#include "SukunaSlash/SlashScarManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogChaosSlashTimeDilation, Log, All);

namespace
{
	void RegisterExistingDynamicClustersOnProxy_Internal(
		const FGeometryCollectionPhysicsProxy* Proxy,
		FChaosDebrisTimeDilationRegistry& Registry)
	{
		if (Proxy == nullptr)
		{
			return;
		}

		TSet<const Chaos::FPBDRigidClusteredParticleHandle*> VisitedTops;
		const TArray<Chaos::FPBDRigidClusteredParticleHandle*> Particles = Proxy->GetUnorderedParticles_Internal();
		for (Chaos::FPBDRigidClusteredParticleHandle* Particle : Particles)
		{
			if (Particle == nullptr)
			{
				continue;
			}

			Chaos::FPBDRigidClusteredParticleHandle* Top = Particle;
			while (Top->Parent() != nullptr)
			{
				Top = Top->Parent();
			}

			if (Top->Disabled() || Top->PhysicsProxy() != Proxy || !Top->IsDynamic() || Top->IsKinematic() || Top->IsAnchored())
			{
				continue;
			}

			bool bAlreadyVisited = false;
			VisitedTops.Add(Top, &bAlreadyVisited);
			if (bAlreadyVisited || !Top->UniqueIdx().IsValid())
			{
				continue;
			}

			// 已在半空下落的碎块若尚未登记，立即按其当前速度纳入时间暂停管辖（SpawnServerTime = -1 表示跳过新切延迟）
			const int32 UniqueIdx = Top->UniqueIdx().Idx;
			if (!Registry.TrackedParticles.Contains(UniqueIdx))
			{
				Registry.RegisterDetachedParticle_Internal(
					UniqueIdx,
					FVector(Top->GetV()),
					FVector(Top->GetW()),
					/*SpawnServerTime=*/-1.0,
					/*bHasExplicitVelocity=*/false);
			}
		}
	}
}

TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> UChaosSlashDestructionSubsystem::EnsureDebrisTimeDilationCallback(
	Chaos::FPBDRigidsSolver* Solver)
{
	if (Solver == nullptr || !DebrisTimeDilationRegistry.IsValid())
	{
		return nullptr;
	}

	if (DebrisTimeDilationCallback == nullptr || RegisteredTimeDilationSolver != Solver)
	{
		if (DebrisTimeDilationCallback != nullptr && RegisteredTimeDilationSolver != nullptr)
		{
			UWorld* World = GetWorld();
			FPhysScene* PhysScene = (World != nullptr) ? World->GetPhysicsScene() : nullptr;
			if (PhysScene != nullptr && PhysScene->GetSolver() == RegisteredTimeDilationSolver)
			{
				RegisteredTimeDilationSolver->UnregisterAndFreeSimCallbackObject_External(DebrisTimeDilationCallback);
			}
		}

		DebrisTimeDilationCallback = Solver->CreateAndRegisterSimCallbackObject_External<FChaosDebrisTimeDilationCallback>(
			DebrisTimeDilationRegistry.ToSharedRef());
		RegisteredTimeDilationSolver = Solver;
	}

	return DebrisTimeDilationRegistry;
}

double UChaosSlashDestructionSubsystem::GetAuthoritativeServerWorldTime() const
{
	const UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return 0.0;
	}

	if (const AGameStateBase* GameState = World->GetGameState())
	{
		return GameState->GetServerWorldTimeSeconds();
	}

	return World->GetTimeSeconds();
}

bool UChaosSlashDestructionSubsystem::ActivateDebrisTimeDilation(
	const FVector& Origin,
	const UChaosDestructionProfile* ProfileOverride)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_Client)
	{
		UE_LOGF(LogChaosSlashTimeDilation, Warning,
			"ActivateDebrisTimeDilation rejected on non-authority world.");
		return false;
	}

	const UChaosDestructionProfile* Profile = ResolveEffectiveProfile(ProfileOverride);
	const double NowServerTime = GetAuthoritativeServerWorldTime();
	const float TargetScale = (Profile != nullptr) ? FMath::Clamp(Profile->DebrisTimeSlowScale, 0.0f, 1.0f) : 0.03f;
	const float DurationSec = (Profile != nullptr) ? FMath::Max(Profile->DebrisTimeSlowDurationSeconds, 0.5f) : 10.0f;
	const float PostCutDelay = (Profile != nullptr) ? FMath::Max(Profile->DebrisTimeSlowPostCutDelaySeconds, 0.0f) : 0.10f;
	const float EaseInSec = (Profile != nullptr) ? FMath::Max(Profile->DebrisTimeSlowEaseInSeconds, 0.0f) : 0.15f;
	const float EaseOutSec = (Profile != nullptr) ? FMath::Max(Profile->DebrisTimeSlowEaseOutSeconds, 0.0f) : 0.0f;
	const float RadiusCm = (Profile != nullptr) ? FMath::Max(Profile->DebrisTimeSlowRadiusCm, 0.0f) : 0.0f;

	FChaosDebrisTimeDilationState NewState;
	NewState.FieldId = NextDebrisTimeFieldId++;
	NewState.bActive = true;
	NewState.TargetTimeScale = TargetScale;
	NewState.ServerStartTime = NowServerTime;
	NewState.ServerEndTime = NowServerTime + static_cast<double>(DurationSec);
	NewState.PostCutDelaySeconds = PostCutDelay;
	NewState.EaseInDuration = EaseInSec;
	NewState.EaseOutDuration = EaseOutSec;
	NewState.Origin = Origin;
	NewState.RadiusCm = RadiusCm;

	if (ASlashScarManager* ScarManager = ASlashScarManager::FindInWorld(World); IsValid(ScarManager) && ScarManager->HasAuthority())
	{
		ScarManager->SetDebrisTimeDilationState(NewState);
	}
	else
	{
		ApplyReplicatedDebrisTimeDilationState(NewState);
	}

	UE_LOGF(LogChaosSlashTimeDilation, Log,
		"Activated debris time dilation #%d: Scale=%.3f Duration=%.2fs PostCutDelay=%.2fs Radius=%.0f ServerTime=%.2f",
		NewState.FieldId, NewState.TargetTimeScale, DurationSec, PostCutDelay, RadiusCm, NowServerTime);

	return true;
}

bool UChaosSlashDestructionSubsystem::DeactivateDebrisTimeDilation(const UChaosDestructionProfile* ProfileOverride)
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_Client)
	{
		UE_LOGF(LogChaosSlashTimeDilation, Warning,
			"DeactivateDebrisTimeDilation rejected on non-authority world.");
		return false;
	}

	const UChaosDestructionProfile* Profile = ResolveEffectiveProfile(ProfileOverride);
	const double NowServerTime = GetAuthoritativeServerWorldTime();
	const float EaseOutSec = (Profile != nullptr)
		? FMath::Max(Profile->DebrisTimeSlowEaseOutSeconds, 0.0f)
		: CurrentDebrisTimeDilationState.EaseOutDuration;

	FChaosDebrisTimeDilationState NewState = CurrentDebrisTimeDilationState;
	NewState.FieldId = NextDebrisTimeFieldId++;
	NewState.bActive = false;
	NewState.ServerEndTime = NowServerTime;
	NewState.EaseOutDuration = EaseOutSec;

	if (ASlashScarManager* ScarManager = ASlashScarManager::FindInWorld(World); IsValid(ScarManager) && ScarManager->HasAuthority())
	{
		ScarManager->SetDebrisTimeDilationState(NewState);
	}
	else
	{
		ApplyReplicatedDebrisTimeDilationState(NewState);
	}

	UE_LOGF(LogChaosSlashTimeDilation, Log,
		"Deactivated debris time dilation #%d at ServerTime=%.2f (EaseOut=%.2fs).",
		NewState.FieldId, NowServerTime, EaseOutSec);

	return true;
}

bool UChaosSlashDestructionSubsystem::ToggleDebrisTimeDilation(
	const FVector& Origin,
	const UChaosDestructionProfile* ProfileOverride)
{
	if (CurrentDebrisTimeDilationState.bActive && IsDebrisTimeDilationActive())
	{
		DeactivateDebrisTimeDilation(ProfileOverride);
		return false;
	}

	return ActivateDebrisTimeDilation(Origin, ProfileOverride);
}

void UChaosSlashDestructionSubsystem::ApplyReplicatedDebrisTimeDilationState(const FChaosDebrisTimeDilationState& NewState)
{
	CurrentDebrisTimeDilationState = NewState;

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	const double AnchorServerTime = GetAuthoritativeServerWorldTime();
	FPhysScene* PhysScene = World->GetPhysicsScene();
	Chaos::FPBDRigidsSolver* Solver = (PhysScene != nullptr) ? static_cast<Chaos::FPBDRigidsSolver*>(PhysScene->GetSolver()) : nullptr;

	if (Solver != nullptr)
	{
		const TSharedPtr<FChaosDebrisTimeDilationRegistry, ESPMode::ThreadSafe> DilationReg = EnsureDebrisTimeDilationCallback(Solver);
		if (DilationReg.IsValid())
		{
			TArray<FGeometryCollectionPhysicsProxy*> ActiveProxies;
			if (NewState.bActive)
			{
				for (TActorIterator<AChaosDestructibleActor> It(World); It; ++It)
				{
					AChaosDestructibleActor* Destructible = *It;
					if (!IsValid(Destructible))
					{
						continue;
					}
					if (UGeometryCollectionComponent* GCComp = Destructible->GetGeometryCollectionComponent(); IsValid(GCComp))
					{
						if (FGeometryCollectionPhysicsProxy* Proxy = GCComp->GetPhysicsProxy())
						{
							ActiveProxies.Add(Proxy);
						}
					}
				}
			}

			Solver->EnqueueCommandImmediate([Solver, DilationReg, NewState, AnchorServerTime, ActiveProxies = MoveTemp(ActiveProxies)]()
			{
				const double SolverTime = static_cast<double>(Solver->GetSolverTime());
				DilationReg->SetState_Internal(NewState, AnchorServerTime, SolverTime);

				for (const FGeometryCollectionPhysicsProxy* Proxy : ActiveProxies)
				{
					RegisterExistingDynamicClustersOnProxy_Internal(Proxy, *DilationReg);
				}
			});
		}
	}

	const float CurrentScale = GetCurrentDebrisTimeScale();
	SyncPooledDebrisTimeDilation(CurrentScale);

	if (IsDebrisTimeDilationActive() || (NewState.EaseOutDuration > UE_SMALL_NUMBER && CurrentScale < (1.0f - UE_KINDA_SMALL_NUMBER)))
	{
		EnsureDebrisTimeDilationTickerActive();
	}
	else
	{
		StopDebrisTimeDilationTicker();
	}
}

float UChaosSlashDestructionSubsystem::GetCurrentDebrisTimeScale() const
{
	return CurrentDebrisTimeDilationState.EvaluateEffectiveScaleAtTime(GetAuthoritativeServerWorldTime(), -1.0);
}

bool UChaosSlashDestructionSubsystem::IsDebrisTimeDilationActive() const
{
	return CurrentDebrisTimeDilationState.IsEffectivelyActiveAtTime(GetAuthoritativeServerWorldTime());
}

void UChaosSlashDestructionSubsystem::TickDebrisTimeDilation(const float DeltaTime)
{
	(void)DeltaTime;

	const float CurrentScale = GetCurrentDebrisTimeScale();
	if (!FMath::IsNearlyEqual(CurrentScale, LastSyncedNiagaraTimeScale, 0.005f))
	{
		SyncPooledDebrisTimeDilation(CurrentScale);
	}

	if (!IsDebrisTimeDilationActive())
	{
		SyncPooledDebrisTimeDilation(1.0f);
		StopDebrisTimeDilationTicker();
	}
}

void UChaosSlashDestructionSubsystem::SyncPooledDebrisTimeDilation(const float TimeScale)
{
	const float ClampedScale = FMath::Clamp(TimeScale, 0.0f, 1.0f);
	LastSyncedNiagaraTimeScale = ClampedScale;

	for (TPair<TWeakObjectPtr<UNiagaraSystem>, FSecondaryDebrisComponentPool>& PoolEntry : PooledDebrisComponents)
	{
		for (TWeakObjectPtr<UNiagaraComponent>& WeakComp : PoolEntry.Value.Components)
		{
			if (UNiagaraComponent* NiagaraComp = WeakComp.Get(); IsValid(NiagaraComp))
			{
				NiagaraComp->SetCustomTimeDilation(ClampedScale);
			}
		}
	}
}

void UChaosSlashDestructionSubsystem::EnsureDebrisTimeDilationTickerActive()
{
	if (!DebrisTimeDilationTickerHandle.IsValid())
	{
		DebrisTimeDilationTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &ThisClass::HandleDebrisTimeDilationTick));
	}
}

void UChaosSlashDestructionSubsystem::StopDebrisTimeDilationTicker()
{
	if (DebrisTimeDilationTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DebrisTimeDilationTickerHandle);
		DebrisTimeDilationTickerHandle.Reset();
	}
}

bool UChaosSlashDestructionSubsystem::HandleDebrisTimeDilationTick(const float DeltaTime)
{
	TickDebrisTimeDilation(DeltaTime);
	return DebrisTimeDilationTickerHandle.IsValid();
}
