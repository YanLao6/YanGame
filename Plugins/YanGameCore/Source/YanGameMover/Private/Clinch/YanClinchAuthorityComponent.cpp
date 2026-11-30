#include "Clinch/YanClinchAuthorityComponent.h"

#include "AbilitySystemComponent.h"
#include "ChaosMover/Backends/ChaosMoverBackendComponent.h"
#include "ChaosMover/ChaosMoverActionTypes.h"
#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Messages/VerbMessageHelpers.h"
#include "MoverComponent.h"
#include "MovementMode.h"
#include "MoverLayeredMove/YanClinchMove.h"
#include "MoverLibrary/MoverTargetingLibrary.h"
#include "MoverMode/Clinch/ChaosCharacterClinchCheck.h"
#include "MoverMode/ContextualSceneMovement.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Security/YanMoverAbilityAuth.h"
#include "UObject/ObjectKey.h"
#include "YanMoverDataModelTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanClinchAuthorityComponent)

UE_DEFINE_GAMEPLAY_TAG(Status_Grabbed, "Status.Grabbed");

namespace
{
	// 仅在服务端游戏线程访问。入队前同时占用双方。
	TMap<FObjectKey, TWeakObjectPtr<UYanClinchAuthorityComponent>> ClinchParticipants;
	uint64 LastClinchSessionId = 0;

	bool HasClinchMove(const UMoverComponent* Mover, uint64 SessionId, bool bIncludeQueued = false)
	{
		if (!IsValid(Mover) || !Mover->IsRegistered())
		{
			return false;
		}
		const FLayeredMoveGroup& Moves = Mover->GetSyncState().LayeredMoves;
		const auto MatchesSession = [SessionId](const TSharedPtr<FLayeredMoveBase>& Move)
		{
			if (!Move || Move->GetScriptStruct() != FYanLayeredMove_Clinch::StaticStruct())
			{
				return false;
			}
			const auto& Clinch = static_cast<const FYanLayeredMove_Clinch&>(*Move);
			return Clinch.SessionId == SessionId && !Clinch.bSessionEnded;
		};
		return Moves.GetActiveMoves().ContainsByPredicate(MatchesSession)
			|| (bIncludeQueued && Moves.GetQueuedMoves().ContainsByPredicate(MatchesSession));
	}

	UChaosMoverSimulation* GetStandaloneSimulation(const AActor* Actor)
	{
		auto* Backend = Actor ? Actor->FindComponentByClass<UChaosMoverBackendComponent>() : nullptr;
		return IsValid(Backend) ? Backend->GetSimulation() : nullptr;
	}

	bool ReachedFrame(const UMoverComponent* Mover, int32 Frame)
	{
		return !IsValid(Mover) || Mover->GetLastTimeStep().ServerFrame >= Frame;
	}

	bool IsSceneLocked(const UMoverComponent& Mover)
	{
		return FContextualSceneMovementState::IsInSceneMode(Mover.GetSyncState())
			|| FContextualSceneMovementState::IsLocked(Mover.GetSyncState(), Mover.GetLastTimeStep().BaseSimTimeMs);
	}
}

struct UYanClinchAuthorityComponent::FClinchSession
{
	enum class EState : uint8
	{
		Committing,
		AwaitingStart,
		ApplyingStun,
		Active,
		Ending
	};

	uint64 Id = 0;
	FObjectKey InstigatorKey;
	FObjectKey TargetKey;
	TWeakObjectPtr<AActor> Target;
	TWeakObjectPtr<UMoverComponent> AttackerMover;
	TWeakObjectPtr<UMoverComponent> TargetMover;
	TWeakObjectPtr<UNetworkPhysicsComponent> AttackerPhysics;
	TWeakObjectPtr<UNetworkPhysicsComponent> TargetPhysics;
	TWeakObjectPtr<UAbilitySystemComponent> TargetASC;
	TArray<FActiveGameplayEffectHandle, TInlineAllocator<2>> Effects;
	FActiveGameplayEffectHandle StunHandle;
	int32 StartFrame = INDEX_NONE;
	int32 EndFrame = INDEX_NONE;
	EState State = EState::Committing;
	bool bOwnsGrabbedTag = false;

	bool CanBreakFree() const
	{
		if (State != EState::Active)
		{
			return false;
		}
		const auto* ASC = TargetASC.Get();
		const auto* World = ASC ? ASC->GetWorld() : nullptr;
		const auto* Stun = ASC && StunHandle.IsValid() ? ASC->GetActiveGameplayEffect(StunHandle) : nullptr;
		return !Stun || Stun->bIsInhibited || !World || Stun->GetTimeRemaining(World->GetTimeSeconds()) <= 0.f;
	}

	void RemoveEffects()
	{
		const auto AppliedEffects = MoveTemp(Effects);
		const bool bRemoveGrabbedTag = bOwnsGrabbedTag;
		bOwnsGrabbedTag = false;
		for (const FActiveGameplayEffectHandle& Handle : AppliedEffects)
		{
			if (UAbilitySystemComponent* ASC = TargetASC.Get())
			{
				ASC->RemoveActiveGameplayEffect(Handle, /*StacksToRemove=*/1);
			}
		}
		if (UAbilitySystemComponent* ASC = TargetASC.Get(); ASC && bRemoveGrabbedTag)
		{
			ASC->RemoveLooseGameplayTag(Status_Grabbed, 1, EGameplayTagReplicationState::CountToOwner);
		}
	}
};

UYanClinchAuthorityComponent::UYanClinchAuthorityComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UYanClinchAuthorityComponent::BeginPlay()
{
	Super::BeginPlay();

	// 裁决是服务器独有的职责，客户端上连 tick 都不必开
	const AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority())
	{
		SetComponentTickEnabled(false);
		return;
	}

	CachedMoverComp = Owner->FindComponentByClass<UMoverComponent>();
	if (!CachedMoverComp)
	{
		UE_LOG(LogChaosMover, Warning, TEXT("UYanClinchAuthorityComponent 所在 Actor 未挂载 MoverComponent，抓取裁决不会生效"));
		SetComponentTickEnabled(false);
	}
}

void UYanClinchAuthorityComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	EndClinch();
	ClearClinch();
	Super::EndPlay(EndPlayReason);
}

void UYanClinchAuthorityComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (Session)
	{
		UpdateClinch();
		return;
	}
	if (!IsValid(CachedMoverComp) || IsParticipant(GetOwner()) || UWallGrindAuthorityComponent::IsParticipant(GetOwner()))
	{
		return;
	}

	const auto* Input = CachedMoverComp->GetLastInputCmd().InputCollection.FindDataByType<FYanCharacterInputs>();
	if (!Input || !Input->bWantsToClinch)
	{
		return;
	}

	static const FGameplayTag ClinchTag = FGameplayTag::RequestGameplayTag(TEXT("Mover.Auth.Clinch"));
	const auto* Security = GetWorld()->GetSubsystem<UYanMoverSecuritySubsystem>();
	const auto Auth = Security ? Security->FindAuth(GetOwner()) : nullptr;
	if (Auth && Auth->CanConsumeWindowActivation(ClinchTag))
	{
		ResolveClinch(*Auth, ClinchTag);
	}
}

void UYanClinchAuthorityComponent::ResolveClinch(FYanMoverAbilityAuth& Auth, FGameplayTag Channel)
{
	AActor* Owner = GetOwner();
	const auto FindSettings = [](const TArray<TObjectPtr<UBaseMovementModeTransition>>& Transitions)
	{
		const auto* Match = Transitions.FindByPredicate([](const auto& Transition)
		{
			return Cast<UChaosCharacterClinchCheck>(Transition.Get()) != nullptr;
		});
		return Match ? Cast<UChaosCharacterClinchCheck>(Match->Get()) : nullptr;
	};
	const auto* Mode = CachedMoverComp->GetMovementMode();
	const auto* Settings = Mode ? FindSettings(Mode->Transitions) : nullptr;
	if (!Settings)
	{
		Settings = FindSettings(CachedMoverComp->Transitions);
	}
	const FVector Velocity = CachedMoverComp->GetVelocity();
	if (!Settings || CachedMoverComp->HasGameplayTag(Mover_IsClinched, true)
	    || Velocity.SizeSquared2D() < FMath::Square(static_cast<double>(MinImpactSpeed)))
	{
		return;
	}

	const FVector Origin = CachedMoverComp->GetUpdatedComponentTransform().GetLocation();
	FVector AttackerAnchor;
	APawn* Target = UMoverTargetingLibrary::FindClinchTarget(CachedMoverComp, VerifyRadius, VerifyHalfAngle, SurfaceClearance, AttackerAnchor);
	UMoverComponent* TargetMover = Target ? Target->FindComponentByClass<UMoverComponent>() : nullptr;
	if (!IsValid(TargetMover) || Target == Owner || IsParticipant(Target) || UWallGrindAuthorityComponent::IsParticipant(Target)
	    || TargetMover->HasGameplayTag(Mover_IsClinched, true) || !Settings->CanClinchTo(Origin, Velocity, AttackerAnchor))
	{
		return;
	}
	const double AttackerNowMs = CachedMoverComp->GetLastTimeStep().BaseSimTimeMs;
	const double TargetNowMs = TargetMover->GetLastTimeStep().BaseSimTimeMs;
	if (IsSceneLocked(*CachedMoverComp) || IsSceneLocked(*TargetMover))
	{
		return;
	}

	const bool bStandalone = Owner->GetNetMode() == NM_Standalone;
	auto* AttackerPhysics = Owner->FindComponentByClass<UNetworkPhysicsComponent>();
	auto* TargetPhysics = Target->FindComponentByClass<UNetworkPhysicsComponent>();
	int32 DelayFrames = 0;
	double SchedulingDelayMs = 0.0;
	if (bStandalone)
	{
		if (!IsValid(GetStandaloneSimulation(Owner)) || !IsValid(GetStandaloneSimulation(Target)))
		{
			return;
		}
	}
	else
	{
		auto* Scene = Owner->GetWorld()->GetPhysicsScene();
		auto* Solver = Scene ? Scene->GetSolver() : nullptr;
		if (!AttackerPhysics || !AttackerPhysics->GetNetworkPhysicsComponent_Internal()
		    || !TargetPhysics || !TargetPhysics->GetNetworkPhysicsComponent_Internal()
		    || !Solver || !Solver->IsUsingFixedDt() || Solver->GetAsyncDeltaTime() <= 0.0)
		{
			return;
		}
		const auto GetDelay = [](AActor* Actor)
		{
			const auto* Config = Actor->FindComponentByClass<UNetworkPhysicsSettingsComponent>();
			return Config ? Config->GetSettings().GeneralSettings.EventSchedulingMinDelaySeconds
				: UPhysicsSettings::Get()->PhysicsPrediction.MaxSupportedLatencyPrediction;
		};
		const double StepSeconds = Solver->GetAsyncDeltaTime();
		DelayFrames = FMath::Max(1, FMath::CeilToInt32(FMath::Max(GetDelay(Owner), GetDelay(Target)) / StepSeconds));
		SchedulingDelayMs = DelayFrames * StepSeconds * 1000.0;
	}

	const FVector TargetAnchor = TargetMover->GetUpdatedComponentTransform().GetLocation();
	const FVector ToAttacker = (Origin - TargetAnchor).GetSafeNormal2D();
	const double FallStartMs = FMath::Max(AttackerNowMs, TargetNowMs) + SchedulingDelayMs
		+ FMath::Min3(static_cast<double>(FallDelayMs), static_cast<double>(Settings->MaxFallDelayMs), static_cast<double>(MaxFallDelayMs));
	const FVector Gravity = CachedMoverComp->GetGravityAcceleration();
	const float DurationMs = FMath::Min(Settings->MaxDurationMs, MaxDurationSeconds * 1000.f);
	if (DurationMs <= 0.f || !Auth.TryConsumeWindowActivation(Channel))
	{
		return;
	}

	const auto Current = MakeShared<FClinchSession>();
	Session = Current;
	Current->Id = ++LastClinchSessionId;
	Current->InstigatorKey = FObjectKey(Owner);
	Current->TargetKey = FObjectKey(Target);
	Current->Target = Target;
	Current->AttackerMover = CachedMoverComp;
	Current->TargetMover = TargetMover;
	Current->AttackerPhysics = AttackerPhysics;
	Current->TargetPhysics = TargetPhysics;
	Current->TargetASC = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(Target);
	ClinchParticipants.Add(Owner, this);
	ClinchParticipants.Add(Target, this);
	Target->OnEndPlay.AddUniqueDynamic(this, &ThisClass::OnTargetEndPlay);

	FYanLayeredMove_Clinch AttackerMove;
	AttackerMove.StartLocation = Origin;
	AttackerMove.AnchorLocation = AttackerAnchor;
	AttackerMove.PullDurationMs = Settings->PullDurationMs;
	AttackerMove.EaseExponent = Settings->EaseExponent;
	AttackerMove.MaxHoldSpeed = Settings->MaxHoldSpeed;
	AttackerMove.DurationMs = DurationMs;
	AttackerMove.SessionId = Current->Id;
	AttackerMove.FallStartSimTimeMs = FallStartMs;
	AttackerMove.Gravity = Gravity;
	AttackerMove.bControlOrientation = false;
	AttackerMove.PreferredClinchMode = Settings->TransitionToMode;

	FYanLayeredMove_Clinch TargetMove;
	TargetMove.StartLocation = TargetAnchor;
	TargetMove.AnchorLocation = TargetAnchor;
	TargetMove.PullDurationMs = 0.f;
	TargetMove.FallStartSimTimeMs = FallStartMs;
	TargetMove.Gravity = Gravity;
	TargetMove.MaxHoldSpeed = MaxHoldSpeed;
	TargetMove.TargetYaw = ToAttacker.IsNearlyZero() ? Target->GetActorRotation().Yaw : ToAttacker.Rotation().Yaw;
	TargetMove.TurnRateDegrees = TurnRateDegrees;
	TargetMove.DurationMs = DurationMs;
	TargetMove.SessionId = Current->Id;
	TargetMove.bControlOrientation = true;

	// 入队前发布 ASC 状态；Tag/GE 的同步回调可以取消本次提交。
	if (UAbilitySystemComponent* TargetAsc = Current->TargetASC.Get())
	{
		Current->bOwnsGrabbedTag = true;
		TargetAsc->AddLooseGameplayTag(Status_Grabbed, 1, EGameplayTagReplicationState::CountToOwner);
	}
	if (Session == Current && Current->State == FClinchSession::EState::Committing)
	{
		ApplyClinchEffect(*Current, GrabbedEffect);
	}
	if (Session != Current)
	{
		return;
	}
	if (Current->State != FClinchSession::EState::Committing || !Current->Target.IsValid()
	    || !Current->AttackerMover.IsValid() || !Current->TargetMover.IsValid())
	{
		ClearClinch();
		return;
	}

	UWorld* World = GetWorld();
	auto* Scene = World ? World->GetPhysicsScene() : nullptr;
	auto* Solver = Scene ? Scene->GetSolver() : nullptr;
	if (!Solver)
	{
		ClearClinch();
		return;
	}
	if (bStandalone)
	{
		auto* AttackerSim = GetStandaloneSimulation(Owner);
		auto* TargetSim = GetStandaloneSimulation(Target);
		const int32 ApplyFrame = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
		if (!IsValid(AttackerSim) || !IsValid(TargetSim) || ApplyFrame == INDEX_NONE)
		{
			ClearClinch();
			return;
		}

		// ChaosMover 的本地队列按 ServerFrame 消费；保存同一个实际执行帧供双方发布结果核验。
		Current->StartFrame = ApplyFrame;
		Current->State = FClinchSession::EState::AwaitingStart;
		const FMoverTime ApplyTime(ApplyFrame, 0.0);
		const FMoverSchedulingInfo Schedule(ApplyTime, ApplyTime, /*bIsFixedDt=*/true);
		AttackerSim->QueueLayeredMove(FScheduledLayeredMove(Schedule, MakeShared<FYanLayeredMove_Clinch>(AttackerMove)));
		TargetSim->QueueLayeredMove(FScheduledLayeredMove(Schedule, MakeShared<FYanLayeredMove_Clinch>(TargetMove)));
		return;
	}
	if (!Current->AttackerPhysics.IsValid() || !AttackerPhysics->GetNetworkPhysicsComponent_Internal()
	    || !Current->TargetPhysics.IsValid() || !TargetPhysics->GetNetworkPhysicsComponent_Internal())
	{
		ClearClinch();
		return;
	}
	const int32 ApplyFrame = Solver->GetMarshallingManager().GetInternalStep_External() + DelayFrames;
	Current->StartFrame = ApplyFrame;
	Current->State = FClinchSession::EState::AwaitingStart;
	const auto QueueMove = [ApplyFrame](UNetworkPhysicsComponent& Physics, const FYanLayeredMove_Clinch& Move)
	{
		FChaosMoverLayeredMoveAction Action;
		Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
		Action.Move.InitializeAsScriptStruct(FYanLayeredMove_Clinch::StaticStruct(), reinterpret_cast<const uint8*>(&Move));
		Physics.EnqueueScheduledActionAtFrame_External(Action, 0u, ApplyFrame, true);
	};
	QueueMove(*AttackerPhysics, AttackerMove);
	QueueMove(*TargetPhysics, TargetMove);
}

void UYanClinchAuthorityComponent::UpdateClinch()
{
	using EState = FClinchSession::EState;
	const auto Current = Session;
	const auto* AttackerMover = Current->AttackerMover.Get();
	const auto* TargetMover = Current->TargetMover.Get();
	if (Current->State == EState::Ending)
	{
		if (ReachedFrame(AttackerMover, Current->EndFrame) && ReachedFrame(TargetMover, Current->EndFrame)
		    && !HasClinchMove(AttackerMover, Current->Id, /*bIncludeQueued=*/true)
		    && !HasClinchMove(TargetMover, Current->Id, /*bIncludeQueued=*/true))
		{
			ClearClinch();
		}
		return;
	}
	if (Current->State != EState::AwaitingStart && Current->State != EState::Active)
	{
		return;
	}

	const auto* Input = AttackerMover ? AttackerMover->GetLastInputCmd().InputCollection.FindDataByType<FYanCharacterInputs>() : nullptr;
	if (!Current->Target.IsValid() || !TargetMover || !TargetMover->IsRegistered()
	    || !Input || !Input->bWantsToClinch || !AttackerMover->IsRegistered()
	    || IsSceneLocked(*AttackerMover) || IsSceneLocked(*TargetMover))
	{
		EndClinch();
		return;
	}

	const bool bBothActive = HasClinchMove(AttackerMover, Current->Id) && HasClinchMove(TargetMover, Current->Id);
	if (Current->State == EState::Active)
	{
		if (!bBothActive)
		{
			EndClinch();
		}
		return;
	}

	// 只用双方已发布的仿真帧判定开始成功或失败，不用 GT 已经过的帧数。
	if (!ReachedFrame(AttackerMover, Current->StartFrame) || !ReachedFrame(TargetMover, Current->StartFrame))
	{
		return;
	}
	if (!bBothActive)
	{
		EndClinch();
		return;
	}

	Current->State = EState::ApplyingStun;
	Current->StunHandle = ApplyClinchEffect(*Current, StunEffect);
	if (Session == Current && Current->State == EState::ApplyingStun)
	{
		Current->State = EState::Active;
	}
}

void UYanClinchAuthorityComponent::EndClinch()
{
	using EState = FClinchSession::EState;
	const auto Current = Session;
	if (!Current || Current->State == EState::Ending)
	{
		return;
	}
	Current->State = EState::Ending;
	if (Current->StartFrame == INDEX_NONE)
	{
		return;
	}

	UWorld* World = GetWorld();
	const bool bStandalone = World && World->GetNetMode() == NM_Standalone;
	const int32 UpcomingFrame = UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
	Current->EndFrame = FMath::Max(Current->StartFrame, UpcomingFrame);
	FClinchEndEffect Stop;
	Stop.SessionId = Current->Id;
	const auto QueueStop = [&](UMoverComponent* Mover, UNetworkPhysicsComponent* Physics)
	{
		if (!IsValid(Mover) || !Mover->IsRegistered())
		{
			return;
		}
		if (bStandalone)
		{
			if (auto* Simulation = GetStandaloneSimulation(Mover->GetOwner()); IsValid(Simulation))
			{
				const FMoverSchedulingInfo Schedule(FMoverTime(UpcomingFrame, 0.0), FMoverTime(Current->EndFrame, 0.0), /*bIsFixedDt=*/true);
				Simulation->QueueInstantMovementEffect(FScheduledInstantMovementEffect(Schedule, MakeShared<FClinchEndEffect>(Stop)));
			}
		}
		else if (IsValid(Physics) && Physics->GetNetworkPhysicsComponent_Internal())
		{
			FChaosMoverInstantMovementEffectAction Action;
			Action.AuthorStyle = FNetworkPhysicsActionPayload::EActionAuthorStyle::Authority;
			Action.Effect.InitializeAsScriptStruct(FClinchEndEffect::StaticStruct(), reinterpret_cast<const uint8*>(&Stop));
			Physics->EnqueueScheduledActionAtFrame_External(Action, 0u, Current->EndFrame, true);
		}
		else
		{
			Mover->QueueInstantMovementEffect(MakeShared<FClinchEndEffect>(Stop));
		}
	};
	QueueStop(Current->AttackerMover.Get(), Current->AttackerPhysics.Get());
	QueueStop(Current->TargetMover.Get(), Current->TargetPhysics.Get());
}

void UYanClinchAuthorityComponent::ClearClinch()
{
	const auto Current = MoveTemp(Session);
	if (!Current)
	{
		return;
	}
	ClinchParticipants.Remove(Current->InstigatorKey);
	ClinchParticipants.Remove(Current->TargetKey);
	if (AActor* Target = Current->Target.Get())
	{
		Target->OnEndPlay.RemoveDynamic(this, &ThisClass::OnTargetEndPlay);
	}
	Current->RemoveEffects();
}

void UYanClinchAuthorityComponent::OnTargetEndPlay(AActor* Target, EEndPlayReason::Type EndPlayReason)
{
	EndClinch();
}

void UYanClinchAuthorityComponent::OnClinchAbilityEnded(const AActor* Instigator)
{
	if (const auto* Entry = ClinchParticipants.Find(Instigator))
	{
		if (auto* Authority = Entry->Get(); Authority && Authority->Session && Authority->Session->InstigatorKey == FObjectKey(Instigator))
		{
			Authority->EndClinch();
		}
	}
}

bool UYanClinchAuthorityComponent::IsParticipant(const AActor* Actor)
{
	const auto* Entry = IsInGameThread() && Actor ? ClinchParticipants.Find(FObjectKey(Actor)) : nullptr;
	return Entry && Entry->IsValid();
}

void UYanClinchAuthorityComponent::BreakFree(AActor* Target)
{
	if (!IsInGameThread() || !IsValid(Target) || !Target->HasAuthority())
	{
		return;
	}
	if (const auto* Entry = ClinchParticipants.Find(FObjectKey(Target)))
	{
		if (auto* Authority = Entry->Get(); Authority && Authority->Session && Authority->Session->Target.Get() == Target
		    && Authority->Session->CanBreakFree())
		{
			Authority->EndClinch();
		}
	}
}

FActiveGameplayEffectHandle UYanClinchAuthorityComponent::ApplyClinchEffect(FClinchSession& Current, TSubclassOf<UGameplayEffect> EffectClass) const
{
	UAbilitySystemComponent* Source = UVerbMessageHelpers::GetAbilitySystemComponentFromObject(GetOwner());
	UAbilitySystemComponent* Target = Current.TargetASC.Get();
	if (!EffectClass || !IsValid(Source) || !IsValid(Target))
	{
		return {};
	}
	FGameplayEffectQuery Query;
	Query.EffectDefinition = EffectClass;
	TMap<FActiveGameplayEffectHandle, int32> ExistingStacks;
	for (const FActiveGameplayEffectHandle& Handle : Target->GetActiveEffects(Query))
	{
		ExistingStacks.Add(Handle, Target->GetCurrentStackCount(Handle));
	}
	FGameplayEffectContextHandle Context = Source->MakeEffectContext();
	Context.AddInstigator(Source->GetAvatarActor(), Source->GetAvatarActor());
	const FGameplayEffectSpecHandle Spec = Source->MakeOutgoingSpec(EffectClass, 1.f, Context);
	if (!Spec.IsValid())
	{
		return {};
	}
	const auto Handle = Source->ApplyGameplayEffectSpecToTarget(*Spec.Data, Target);
	if (IsValid(Target) && Handle.IsValid() && Target->GetCurrentStackCount(Handle) > ExistingStacks.FindRef(Handle))
	{
		Current.Effects.Add(Handle);
	}
	if (Session.Get() != &Current)
	{
		Current.RemoveEffects();
	}
	return Handle;
}
