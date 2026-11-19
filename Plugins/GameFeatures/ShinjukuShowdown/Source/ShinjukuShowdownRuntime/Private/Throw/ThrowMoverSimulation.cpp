#include "Throw/ThrowMoverSimulation.h"

#include "Chaos/ContactModification.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/ResimConsoleVariables.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"
#include "MoverDataModelTypes.h"
#include "MovementMode.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "Throw/ChaosThrowMode.h"
#include "Throw/ThrowComponent.h"
#include "YanMoverComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowMoverSimulation)

DEFINE_LOG_CATEGORY_STATIC(LogThrowSimulation, Log, All);

namespace
{
	struct FThrowPair
	{
		UThrowMoverSimulation* Fighters[2] = {};
		FThrowSyncState Results[2];
		int32 Frame = INDEX_NONE;
		uint8 ConsumedMask = 0;
		bool bHasResults = false;
		bool bResimulating = false;
		bool bRetired = false;
	};

	// 同一 solver 的回调之间不会重叠；锁同时保护注册生命周期和本步首次快照。
	FCriticalSection ThrowPairsLock;
	TMap<Chaos::FPhysicsSolver*, TMap<int32, FThrowPair>> ThrowPairs;

	UE::ChaosMover::FSimulationInputData MakeLockedInputs(const UE::ChaosMover::FSimulationInputData& InputData)
	{
		UE::ChaosMover::FSimulationInputData Result = InputData;
		Result.InputCmd.InputCollection.Empty();
		Result.InputCmd.InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
		if (const FThrowInputs* Input = InputData.InputCmd.InputCollection.FindDataByType<FThrowInputs>())
		{
			Result.InputCmd.InputCollection.FindOrAddMutableDataByType<FThrowInputs>() = *Input;
		}
		return Result;
	}
}

UThrowMoverBackend::UThrowMoverBackend()
{
	SimulationClass = UThrowMoverSimulation::StaticClass();
}

void UThrowMoverBackend::InitSimulation()
{
	check(IsInGameThread());
	UYanMoverComponent* Mover = Cast<UYanMoverComponent>(&GetMoverComponent());
	if (!Mover || !Mover->PrepareMovementConfiguration())
	{
		return;
	}

	AActor* Owner = Mover->GetOwner();
	UThrowComponent* Throw = Owner ? Owner->FindComponentByClass<UThrowComponent>() : nullptr;
	if (!Throw || Throw->ThrowPairId <= 0 || Throw->FighterSlot < 0 || Throw->FighterSlot > 1 || !Throw->ThrowRules.IsValid())
	{
		UE_LOG(LogThrowSimulation, Error, TEXT("%s: 投技后端需要同 Actor 上的投技组件，以及有效的配对编号、槽位和固定帧配置。"), *GetNameSafe(Owner));
		return;
	}
	if (Owner->GetPhysicsReplicationMode() != EPhysicsReplicationMode::Resimulation)
	{
		UE_LOG(LogThrowSimulation, Error, TEXT("%s: 投技双方 Actor 必须使用 Resimulation 物理复制。"), *GetNameSafe(Owner));
		return;
	}
	if (const UNetworkPhysicsSettingsComponent* Settings = Owner->FindComponentByClass<UNetworkPhysicsSettingsComponent>())
	{
		const FNetworkPhysicsSettings& General = Settings->GetSettings().GeneralSettings;
		if (General.bOverrideSimProxyRepMode && General.SimProxyRepMode != EPhysicsReplicationMode::Resimulation)
		{
			UE_LOG(LogThrowSimulation, Error, TEXT("%s: NetworkPhysicsSettings 不能将对手覆盖为非 Resimulation。"), *GetNameSafe(Owner));
			return;
		}
	}
	const UChaosThrowMode* ThrowMode = Cast<UChaosThrowMode>(Mover->MovementModes.FindRef(UChaosThrowMode::ModeName));
	if (!ThrowMode || !ThrowMode->Transitions.IsEmpty() || !Mover->Transitions.IsEmpty()
		|| !Mover->MovementModes.FindRef(DefaultModeNames::Falling))
	{
		UE_LOG(LogThrowSimulation, Error, TEXT("%s: 投技 Mover 需要 Throw/Falling 模式，且全局转换和 Throw 模式转换必须为空。"), *GetNameSafe(Owner));
		return;
	}

	// Chaos 后端在初始化同步状态时读取持久类型；重试初始化不重复注册。
	Mover->PersistentSyncStateDataTypes.RemoveAll([](const FMoverDataPersistence& Entry)
	{
		return Entry.RequiredType == FThrowSyncState::StaticStruct();
	});
	Mover->PersistentSyncStateDataTypes.Emplace(FThrowSyncState::StaticStruct(), true);
	ThrowComponent = Throw;
	Super::InitSimulation();
}

void UThrowMoverBackend::ConsumeOutputData(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationOutputData& OutputData)
{
	Super::ConsumeOutputData(TimeStep, OutputData);
	if (UThrowComponent* Throw = ThrowComponent.Get())
	{
		const UThrowMoverSimulation* ThrowSimulation = Cast<UThrowMoverSimulation>(GetSimulation());
		Throw->ConsumeThrowOutput(TimeStep, OutputData.SyncState, ThrowSimulation ? ThrowSimulation->GetPairedThrowComponent_GameThread() : nullptr);
	}
}

void UThrowMoverSimulation::OnInit()
{
	Super::OnInit();
	check(IsInGameThread());
	const AActor* Owner = GetTypedOuter<AActor>();
	const UThrowComponent* Throw = Owner ? Owner->FindComponentByClass<UThrowComponent>() : nullptr;
	if (!Throw || !Solver || Throw->ThrowPairId <= 0 || Throw->FighterSlot < 0 || Throw->FighterSlot > 1
		|| !Throw->ThrowRules.IsValid() || Chaos::ResimConsoleVars::bIsBubbleResimEnabled)
	{
		UE_LOG(LogThrowSimulation, Error, TEXT("投技仿真注册失败：需要有效配对、同一 solver 和关闭 bubble resim。"));
		return;
	}
	PairId = Throw->ThrowPairId;
	FighterSlot = Throw->FighterSlot;
	Rules = Throw->ThrowRules;
	FScopeLock Lock(&ThrowPairsLock);
	FThrowPair& Pair = ThrowPairs.FindOrAdd(Solver).FindOrAdd(PairId);
	if (Pair.bRetired || (Pair.Fighters[FighterSlot] && Pair.Fighters[FighterSlot] != this))
	{
		UE_LOG(LogThrowSimulation, Error, TEXT("投技配对 %d 的槽位 %d 已被占用。"), PairId, FighterSlot);
		return;
	}
	Pair.Fighters[FighterSlot] = this;
	Pair.bHasResults = false;
	Pair.ConsumedMask = 0;
	bRegisteredForThrows = true;
}

void UThrowMoverSimulation::OnDeinit()
{
	{
		FScopeLock Lock(&ThrowPairsLock);
		if (TMap<int32, FThrowPair>* SolverPairs = ThrowPairs.Find(Solver))
		{
			if (FThrowPair* Pair = SolverPairs->Find(PairId))
			{
				if (bRegisteredForThrows && Pair->Fighters[FighterSlot] == this)
				{
					Pair->Fighters[FighterSlot] = nullptr;
					// 一方离场后不接受换人；双方销毁并清空该配对后才能建立新对局。
					Pair->bRetired = true;
					Pair->bHasResults = false;
					Pair->ConsumedMask = 0;
				}
				if (!Pair->Fighters[0] && !Pair->Fighters[1])
				{
					SolverPairs->Remove(PairId);
				}
			}
			if (SolverPairs->IsEmpty())
			{
				ThrowPairs.Remove(Solver);
			}
		}
		bRegisteredForThrows = false;
	}
	Super::OnDeinit();
}

UThrowComponent* UThrowMoverSimulation::GetPairedThrowComponent_GameThread() const
{
	check(IsInGameThread());
	FScopeLock Lock(&ThrowPairsLock);
	if (!bRegisteredForThrows)
	{
		return nullptr;
	}
	const TMap<int32, FThrowPair>* SolverPairs = ThrowPairs.Find(Solver);
	const FThrowPair* Pair = SolverPairs ? SolverPairs->Find(PairId) : nullptr;
	const UThrowMoverSimulation* Other = Pair && !Pair->bRetired ? Pair->Fighters[1 - FighterSlot] : nullptr;
	AActor* OtherOwner = Other ? Other->GetTypedOuter<AActor>() : nullptr;
	return OtherOwner ? OtherOwner->FindComponentByClass<UThrowComponent>() : nullptr;
}

FThrowParticipantSnapshot UThrowMoverSimulation::CaptureParticipant() const
{
	FThrowParticipantSnapshot Snapshot;
	Snapshot.FighterSlot = FighterSlot;
	FMoverInputCmdContext Inputs;
	BuildNetInputData(Inputs);
	if (const FThrowInputs* ThrowInputs = Inputs.InputCollection.FindDataByType<FThrowInputs>())
	{
		Snapshot.Input = *ThrowInputs;
	}
	if (const FThrowSyncState* State = CurrentSyncState.SyncStateCollection.FindDataByType<FThrowSyncState>())
	{
		Snapshot.State = *State;
	}
	const Chaos::FPBDRigidParticleHandle* Particle = GetControlledParticle();
	Snapshot.bAvailable = bRegisteredForThrows && Particle && !IsNonResimSimProxy()
		&& !Chaos::ResimConsoleVars::bIsBubbleResimEnabled
		&& !CurrentSyncState.LayeredMoves.HasAnyMoves() && !CurrentSyncState.LayeredMoveInstances.HasAnyMoves()
		&& !CurrentSyncState.MovementModifiers.HasAnyMoves();
	if (Particle)
	{
		Snapshot.Location = Particle->GetX();
		Snapshot.Forward = FQuat(Particle->GetR()).GetForwardVector();
	}
	const TWeakObjectPtr<const UBaseMovementMode> Mode = FindMovementModeByName(CurrentSyncState.MovementMode);
	Snapshot.bGrounded = Mode.IsValid() && Mode->HasGameplayTag(Mover_IsOnGround, true);
	// 平地对局中的起手和恢复均属地面动作，包括被投方落地后的恢复阶段。
	if (CurrentSyncState.MovementMode == UChaosThrowMode::ModeName && Snapshot.State.IsMovementLocked()
		&& Snapshot.State.Phase != EThrowPhase::Holding && Snapshot.State.Phase != EThrowPhase::Throwing)
	{
		Snapshot.bGrounded = true;
	}
	return Snapshot;
}

FThrowSyncState UThrowMoverSimulation::ResolvePair(const FMoverTimeStep& TimeStep)
{
	FScopeLock Lock(&ThrowPairsLock);
	const auto UnpairedState = [this]()
	{
		FThrowParticipantSnapshot Self = CaptureParticipant();
		FThrowParticipantSnapshot Missing;
		Missing.bAvailable = false;
		FThrowSyncState Result;
		FThrowSyncState Unused;
		ThrowSimulation::StepPair(Rules, 0, Self, Missing, Result, Unused);
		return Result;
	};
	if (!bRegisteredForThrows)
	{
		return UnpairedState();
	}
	TMap<int32, FThrowPair>* SolverPairs = ThrowPairs.Find(Solver);
	FThrowPair* Pair = SolverPairs ? SolverPairs->Find(PairId) : nullptr;
	if (!Pair || Pair->bRetired || !Pair->Fighters[0] || !Pair->Fighters[1])
	{
		return UnpairedState();
	}
	const uint8 SlotMask = static_cast<uint8>(1u << FighterSlot);
	if (!Pair->bHasResults || Pair->Frame != TimeStep.ServerFrame || Pair->bResimulating != TimeStep.bIsResimulating)
	{
		const FThrowParticipantSnapshot First = Pair->Fighters[0]->CaptureParticipant();
		const FThrowParticipantSnapshot Second = Pair->Fighters[1]->CaptureParticipant();
		ThrowSimulation::StepPair(Pair->Fighters[0]->Rules, TimeStep.ServerFrame, First, Second, Pair->Results[0], Pair->Results[1]);
		Pair->Frame = TimeStep.ServerFrame;
		Pair->bResimulating = TimeStep.bIsResimulating;
		Pair->ConsumedMask = 0;
		Pair->bHasResults = true;
	}
	if (!ensureMsgf((Pair->ConsumedMask & SlotMask) == 0, TEXT("投技同一物理步被同一角色重复消费。")))
	{
		return UnpairedState();
	}
	const FThrowSyncState Result = Pair->Results[FighterSlot];
	Pair->ConsumedMask |= SlotMask;
	if (Pair->ConsumedMask == 3)
	{
		// 相同 ServerFrame 可以再次重演；不能把帧号当作永久缓存键。
		Pair->bHasResults = false;
	}
	return Result;
}

void UThrowMoverSimulation::OnPreSimulationTick(const FMoverTimeStep& TimeStep, const UE::ChaosMover::FSimulationInputData& InputData)
{
	FrameThrowState = ResolvePair(TimeStep);
	CurrentSyncState.SyncStateCollection.FindOrAddMutableDataByType<FThrowSyncState>() = FrameThrowState;
	if (FrameThrowState.IsMovementLocked())
	{
		const UE::ChaosMover::FSimulationInputData LockedInputs = MakeLockedInputs(InputData);
		Super::OnPreSimulationTick(TimeStep, LockedInputs);
		QueueNextMovementMode(UChaosThrowMode::ModeName);
	}
	else
	{
		Super::OnPreSimulationTick(TimeStep, InputData);
		if (CurrentSyncState.MovementMode == UChaosThrowMode::ModeName)
		{
			QueueNextMovementMode(DefaultModeNames::Falling);
		}
	}
}

void UThrowMoverSimulation::OnSimulationTick(const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep,
	const UE::ChaosMover::FSimulationInputData& InputData, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	if (!FrameThrowState.IsMovementLocked())
	{
		Super::OnSimulationTick(SimContext, TimeStep, InputData, OutputData);
		return;
	}
	const UE::ChaosMover::FSimulationInputData LockedInputs = MakeLockedInputs(InputData);
	Super::OnSimulationTick(SimContext, TimeStep, LockedInputs, OutputData);
}

void UThrowMoverSimulation::OnPostSimulationTick(const FMoverTimeStep& TimeStep, UE::ChaosMover::FSimulationOutputData& OutputData)
{
	if (FrameThrowState.IsMovementLocked() && OutputData.SyncState.MovementMode != UChaosThrowMode::ModeName)
	{
		// 外部模式强制切换不继续保留投技锁，下一帧双方一致性检查会解除配对。
		FrameThrowState.ResetInteraction();
	}
	OutputData.SyncState.SyncStateCollection.FindOrAddMutableDataByType<FThrowSyncState>() = FrameThrowState;
	Super::OnPostSimulationTick(TimeStep, OutputData);
}

void UThrowMoverSimulation::OnModifyContacts(const FMoverTimeStep& TimeStep,
	const UE::ChaosMover::FSimulationInputData& InputData, const UE::ChaosMover::FSimulationOutputData& OutputData,
	Chaos::FCollisionContactModifier& Modifier)
{
	Super::OnModifyContacts(TimeStep, InputData, OutputData, Modifier);
	if (FighterSlot != 0 || !bRegisteredForThrows
		|| (FrameThrowState.Phase != EThrowPhase::Holding && FrameThrowState.Phase != EThrowPhase::Throwing))
	{
		return;
	}
	FScopeLock Lock(&ThrowPairsLock);
	const TMap<int32, FThrowPair>* SolverPairs = ThrowPairs.Find(Solver);
	const FThrowPair* Pair = SolverPairs ? SolverPairs->Find(PairId) : nullptr;
	const UThrowMoverSimulation* Partner = Pair && !Pair->bRetired ? Pair->Fighters[1] : nullptr;
	if (!Partner || Partner->FrameThrowState.Phase != FrameThrowState.Phase
		|| Partner->FrameThrowState.GrabFrame != FrameThrowState.GrabFrame
		|| Partner->FrameThrowState.AttackSequence != FrameThrowState.AttackSequence
		|| Partner->FrameThrowState.bVictim == FrameThrowState.bVictim)
	{
		return;
	}
	Chaos::FPBDRigidParticleHandle* Self = GetControlledParticle();
	Chaos::FPBDRigidParticleHandle* Other = Partner->GetControlledParticle();
	if (!Self || !Other)
	{
		return;
	}
	for (Chaos::FContactPairModifier& Contact : Modifier.GetContacts(Self))
	{
		const auto Particles = Contact.GetParticlePair();
		if (Particles[0] == Other || Particles[1] == Other)
		{
			Contact.Disable();
		}
	}
}
