#include "Domain/DomainExpansionComponent.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "AttributeSets/YanHealthSet.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Components/YanTechniqueComponent.h"
#include "Domain/DomainEntryPoint.h"
#include "Domain/DomainExpansionClientComponent.h"
#include "Domain/DomainExpansionInternal.h"
#include "Domain/DomainExteriorActor.h"
#include "Domain/DomainGameplayTags.h"
#include "Domain/GameplayAbility_DomainExpansion.h"
#include "Domain/LevelInstanceDefinition.h"
#include "Domain/PersistentDomainActor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayAbilitySpec.h"
#include "ModularTeamSubsystem.h"
#include "MoverComponent.h"
#include "MoverEffect/YanTeleportEffect.h"
#include "MoverLibrary/MoverMovementLibrary.h"
#include "SukunaSlash/SliceableTargetInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DomainExpansionComponent)

DEFINE_LOG_CATEGORY_STATIC(LogDomainExpansion, Log, All);

namespace
{
	int32 NextDomainSessionId = 1;

	FTransform GetExteriorTransform(const APawn* Pawn)
	{
		const UCapsuleComponent* Capsule      = Cast<UCapsuleComponent>(Pawn->GetRootComponent());
		const FVector            FeetLocation = Capsule
			                             ? Capsule->GetComponentLocation() - Capsule->GetUpVector() * Capsule->GetScaledCapsuleHalfHeight()
			                             : Pawn->GetActorLocation();
		return FTransform(Pawn->GetActorQuat(), FeetLocation);
	}

	UAbilitySystemComponent* GetASC(AActor* Actor)
	{
		return UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Actor);
	}

	APlayerController* GetPlayer(APawn* Pawn)
	{
		return Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	}

	bool IsAlive(APawn* Pawn)
	{
		UAbilitySystemComponent* ASC = GetASC(Pawn);
		return IsValid(Pawn) && ASC && (!ASC->HasAttributeSetForAttribute(UYanHealthSet::GetHealthAttribute())
		                                || ASC->GetNumericAttribute(UYanHealthSet::GetHealthAttribute()) > 0.0f);
	}

	void MovePawn(APawn* Pawn, const FTransform& Destination)
	{
		if (!IsValid(Pawn))
		{
			return;
		}
		// 仅施加水平朝向避免倾斜角色；仅当水平朝向发生实际变化时才同步视角，保持无感进出时的相机 Pitch/Yaw 连续性。
		const FRotator DestinationRotation(0.0f, Destination.Rotator().Yaw, 0.0f);
		const bool     bYawChanged = !FMath::IsNearlyZero(
			FRotator::NormalizeAxis(DestinationRotation.Yaw - Pawn->GetActorRotation().Yaw), 1.0f);

		if (UMoverComponent* Mover = Pawn->FindComponentByClass<UMoverComponent>())
		{
			TSharedPtr<FYanTeleportEffect> Effect  = MakeShared<FYanTeleportEffect>();
			Effect->TargetLocation                 = Destination.GetLocation();
			Effect->TargetRotation                 = DestinationRotation;
			Effect->bUseActorRotation              = false;
			Effect->bOverrideVelocityAfterTeleport = true;
			Effect->VelocityAfterTeleport          = FVector::ZeroVector;
			Mover->QueueInstantMovementEffect(FQueueInstantMovementEffectParams(Effect));
		}
		else
		{
			Pawn->TeleportTo(Destination.GetLocation(), DestinationRotation);
		}
		if (bYawChanged)
		{
			if (APlayerController* Player = GetPlayer(Pawn))
			{
				UDomainExpansionClientComponent::GetOrCreate(Player)->ClientSetView(DestinationRotation);
			}
		}
	}

	void ApplyEffects(UAbilitySystemComponent*                    Source,
	                  UAbilitySystemComponent*                    Target,
	                  const TArray<TSubclassOf<UGameplayEffect>>& Effects,
	                  TArray<FActiveGameplayEffectHandle>&        Handles)
	{
		if (!Source || !Target)
		{
			return;
		}
		for (const TSubclassOf<UGameplayEffect>& Effect : Effects)
		{
			if (!Effect)
			{
				continue;
			}
			FGameplayEffectContextHandle    Context = Source->MakeEffectContext();
			const FGameplayEffectSpecHandle Spec    = Source->MakeOutgoingSpec(Effect, 1.0f, Context);
			if (Spec.IsValid())
			{
				const FActiveGameplayEffectHandle Handle = Source->ApplyGameplayEffectSpecToTarget(*Spec.Data, Target);
				if (Handle.IsValid())
				{
					Handles.Add(Handle);
				}
			}
		}
	}

	void RemoveEffects(UAbilitySystemComponent* ASC, TArray<FActiveGameplayEffectHandle>& Handles)
	{
		if (ASC)
		{
			for (const FActiveGameplayEffectHandle& Handle : Handles)
			{
				ASC->RemoveActiveGameplayEffect(Handle);
			}
		}
		Handles.Reset();
	}

	void ExecuteDomainCue(UAbilitySystemComponent* ASC, const FGameplayTag& CueTag, const FVector& Location, AActor* Instigator)
	{
		if (!ASC || !CueTag.IsValid())
		{
			return;
		}
		FGameplayCueParameters Params;
		Params.Location        = Location;
		Params.Instigator      = Instigator;
		Params.EffectCauser    = Instigator;
		ASC->ExecuteGameplayCue(CueTag, Params);
	}

	void ReturnPawn(APawn* Pawn, FTransform& Destination)
	{
		if (!IsValid(Pawn))
		{
			return;
		}
		FVector Location = Destination.GetLocation();
		if (Pawn->GetWorld()->FindTeleportSpot(Pawn, Location, Destination.Rotator()))
		{
			Destination.SetLocation(Location);
			MovePawn(Pawn, Destination);
		}
	}

	void ApplyDomainDamageDrain(UAbilitySystemComponent* ASC, const FGameplayAttribute& DomainAttribute, float HealthDelta, float DrainRatio)
	{
		if (!ASC || !DomainAttribute.IsValid() || HealthDelta <= KINDA_SMALL_NUMBER || DrainRatio <= 0.0f)
		{
			return;
		}
		if (!ASC->HasAttributeSetForAttribute(DomainAttribute))
		{
			return;
		}
		const float CurrentBase = ASC->GetNumericAttributeBase(DomainAttribute);
		const float NextBase    = FMath::Max(0.0f, CurrentBase - HealthDelta * DrainRatio);
		ASC->SetNumericAttributeBase(DomainAttribute, NextBase);
	}

	bool ShouldUnloadInstanceNow(const FDomainExpansionSession& Session, const FDomainStreamedInstance& Instance)
	{
		if (Session.bPendingSukunaDominanceAfterReturn)
		{
			return Instance.Slot != 1;
		}
		return true;
	}

	bool IsHostileCandidate(UWorld* World, APawn* Caster, APawn* Candidate)
	{
		if (!IsValid(Caster) || !IsValid(Candidate) || Caster == Candidate)
		{
			return false;
		}
		if (UModularTeamSubsystem* Teams = World ? World->GetSubsystem<UModularTeamSubsystem>() : nullptr)
		{
			return Teams->CanCauseDamage(Caster, Candidate);
		}
		return true;
	}
}

ADomainEntryPoint::ADomainEntryPoint()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

UDomainExpansionComponent::UDomainExpansionComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = DomainExpansionInternal::IdleCoordinatorTickInterval;
}

UDomainExpansionComponent* UDomainExpansionComponent::Find(AActor* Context)
{
	AGameStateBase* State = Context && Context->GetWorld() ? Context->GetWorld()->GetGameState() : nullptr;
	if (State)
	{
		TInlineComponentArray<UDomainExpansionComponent*> Components(State);
		for (UDomainExpansionComponent* Component : Components)
		{
			if (!Component->bDestroyAfterReturn && !Component->IsBeingDestroyed())
			{
				return Component;
			}
		}
	}
	return nullptr;
}

bool UDomainExpansionComponent::IsPreparing(APawn* Pawn) const
{
	return Preparations.ContainsByPredicate([Pawn](const FDomainPreparation& Item) { return Item.Pawn == Pawn; });
}

EDomainSessionPhase UDomainExpansionComponent::GetSessionPhase(int32 SessionId) const
{
	if (const FDomainExpansionSession* Session = Sessions.FindByPredicate([SessionId](const FDomainExpansionSession& Item) { return Item.Id == SessionId; }))
	{
		return Session->Phase;
	}
	return EDomainSessionPhase::Returning;
}

EDomainClashWinner UDomainExpansionComponent::GetSessionClashWinner(int32 SessionId) const
{
	if (const FDomainExpansionSession* Session = Sessions.FindByPredicate([SessionId](const FDomainExpansionSession& Item) { return Item.Id == SessionId; }))
	{
		return Session->ClashWinner;
	}
	return EDomainClashWinner::None;
}

int32 UDomainExpansionComponent::GetSessionId(AActor* Actor) const
{
	if (UAbilitySystemComponent* ASC = GetASC(Actor))
	{
		Actor = ASC->GetAvatarActor();
	}
	TInlineComponentArray<UDomainExpansionComponent*> Components(GetOwner());
	for (const UDomainExpansionComponent* Component : Components)
	{
		for (const FDomainExpansionSession& Session : Component->Sessions)
		{
			if (Actor && (Session.Self == Actor || Session.Target == Actor))
			{
				return Session.Id;
			}
		}
	}
	return 0;
}

bool UDomainExpansionComponent::CanInteract(AActor* Source, AActor* Target) const
{
	if (!APersistentDomainActor::AreActorsInSameDomainSpace(GetWorld(), Source, Target))
	{
		return false;
	}
	const auto GetInterior = [this](AActor* Actor)
	{
		const int32                                       Id = GetSessionId(Actor);
		TInlineComponentArray<UDomainExpansionComponent*> Components(GetOwner());
		for (const UDomainExpansionComponent* Component : Components)
		{
			const FDomainExpansionSession* Session = Component->Sessions.FindByPredicate([Id](const FDomainExpansionSession& Item) { return Item.Id == Id; });
			if (Session)
			{
				return Session->bNeedsReturn ? Id : 0;
			}
		}
		return 0;
	};
	return GetInterior(Source) == GetInterior(Target);
}

bool UDomainExpansionComponent::Trigger(AActor* Host, TSubclassOf<UGameplayAbility> Ability, APawn* Self, APawn* Target)
{
	UAbilitySystemComponent* ASC  = GetASC(Host);
	FGameplayAbilitySpec*    Spec = ASC && Ability ? ASC->FindAbilitySpecFromClass(Ability) : nullptr;
	if (!Spec)
	{
		UE_LOGF(LogDomainExpansion, Warning, "Trigger failed: Host=%ls missing Spec for Ability=%ls",
			*GetNameSafe(Host), *GetNameSafe(Ability));
		return false;
	}
	FGameplayEventData Event;
	Event.EventTag   = DomainGameplayTags::Event_ShinjukuShowdown_Domain_Start;
	Event.Instigator = Self;
	Event.Target     = Target;
	return ASC->TriggerAbilityFromGameplayEvent(Spec->Handle, ASC->AbilityActorInfo.Get(),
	                                            DomainGameplayTags::Event_ShinjukuShowdown_Domain_Start, &Event, *ASC);
}

bool UDomainExpansionComponent::RegisterPreparation(APawn* Pawn, FGameplayTag HeroTag, TSubclassOf<UGameplayAbility> ExpansionAbility)
{
	UAbilitySystemComponent* ASC = GetASC(Pawn);
	if (bDestroyAfterReturn || !GetOwner()->HasAuthority() || !IsValid(Pawn) || !Pawn->GetController() || !IsAlive(Pawn)
	    || !ASC || !ASC->HasMatchingGameplayTag(HeroTag)
	    || (HeroTag != DomainGameplayTags::PreDomainExpansion_Gojo && HeroTag != DomainGameplayTags::PreDomainExpansion_Sukuna)
	    || !ExpansionAbility || IsPreparing(Pawn) || GetSessionId(Pawn) != 0 || Reserved.Contains(Pawn))
	{
		UE_LOGF(LogDomainExpansion, Verbose, "RegisterPreparation rejected: Pawn=%ls Tag=%ls Ability=%ls",
			*GetNameSafe(Pawn), *HeroTag.ToString(), *GetNameSafe(ExpansionAbility));
		return false;
	}
	for (int32 Index = 0; Index < Preparations.Num(); ++Index)
	{
		const FDomainPreparation Other    = Preparations[Index];
		UAbilitySystemComponent* OtherASC = GetASC(Other.Pawn);
		if (IsAlive(Other.Pawn) && Other.Pawn != Pawn && Other.HeroTag != HeroTag && OtherASC
		    && OtherASC->HasMatchingGameplayTag(Other.HeroTag)
		    && FVector::DistSquared(Pawn->GetActorLocation(), Other.Pawn->GetActorLocation()) <= FMath::Square(MatchDistance))
		{
			ReleasePreparationPresentation(Preparations[Index], true);
			Preparations.RemoveAt(Index);
			RefreshComponentTickInterval();
			Reserved.Add(Pawn);
			Reserved.Add(Other.Pawn);
			APawn*     Gojo       = HeroTag == DomainGameplayTags::PreDomainExpansion_Gojo ? Pawn : Other.Pawn.Get();
			APawn*     Sukuna     = Gojo == Pawn ? Other.Pawn.Get() : Pawn;
			const bool bActivated = Trigger(GetOwner(), AdversarialAbility, Gojo, Sukuna);
			Reserved.Remove(Pawn);
			Reserved.Remove(Other.Pawn);
			UE_LOGF(LogDomainExpansion, Log, "Adversarial clash matched: Gojo=%ls Sukuna=%ls Activated=%d",
				*GetNameSafe(Gojo), *GetNameSafe(Sukuna), bActivated ? 1 : 0);
			return bActivated;
		}
	}
	FDomainPreparation& Preparation = Preparations.AddDefaulted_GetRef();
	Preparation.Pawn                = Pawn;
	Preparation.HeroTag             = HeroTag;
	Preparation.ExpansionAbility    = ExpansionAbility;
	UE_LOGF(LogDomainExpansion, Log, "Preparation registered: Pawn=%ls Tag=%ls", *GetNameSafe(Pawn), *HeroTag.ToString());
	return true;
}

void UDomainExpansionComponent::FinishPreparation(APawn* Pawn, bool bCancelled)
{
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	const int32 Index = Preparations.IndexOfByPredicate([Pawn](const FDomainPreparation& Item) { return Item.Pawn == Pawn; });
	if (Index == INDEX_NONE)
	{
		return;
	}
	FDomainPreparation Preparation = MoveTemp(Preparations[Index]);
	Preparations.RemoveAt(Index);
	if (bCancelled || !IsValid(Pawn) || !IsAlive(Pawn) || GetSessionId(Pawn) != 0)
	{
		ReleasePreparationPresentation(Preparation, true);
		RefreshComponentTickInterval();
		UE_LOGF(LogDomainExpansion, Warning, "FinishPreparation aborted: Pawn=%ls Cancelled=%d Valid=%d Alive=%d SessionId=%d",
			*GetNameSafe(Pawn), bCancelled ? 1 : 0, IsValid(Pawn) ? 1 : 0, IsAlive(Pawn) ? 1 : 0, GetSessionId(Pawn));
		return;
	}

	bool bAllowSoloExpansion    = false;
	bool bAllowNonPlayerTargets = true;
	if (Preparation.ExpansionAbility)
	{
		if (const UGameplayAbility_DomainExpansion* ExpansionCDO = Cast<UGameplayAbility_DomainExpansion>(Preparation.ExpansionAbility->GetDefaultObject()))
		{
			bAllowSoloExpansion    = ExpansionCDO->Domain.Rules.bAllowSoloExpansion;
			bAllowNonPlayerTargets = ExpansionCDO->Domain.Rules.bAllowNonPlayerTargets;
		}
	}

	const double MaxDistanceSq       = FMath::Square(static_cast<double>(MatchDistance));
	APawn*       ClosestPlayerTarget = nullptr;
	double       BestPlayerDistSq    = MaxDistanceSq;
	APawn*       ClosestAITarget     = nullptr;
	double       BestAIDistSq        = MaxDistanceSq;

	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		APawn* Candidate = *It;
		if (!IsValid(Candidate) || Candidate == Pawn || GetSessionId(Candidate) != 0 || Reserved.Contains(Candidate)
		    || !IsAlive(Candidate) || !IsHostileCandidate(GetWorld(), Pawn, Candidate))
		{
			continue;
		}
		const bool bIsPlayerPawn = GetPlayer(Candidate) != nullptr;
		if (!bIsPlayerPawn && !bAllowNonPlayerTargets)
		{
			continue;
		}
		const double DistanceSq = FVector::DistSquared(Pawn->GetActorLocation(), Candidate->GetActorLocation());
		if (bIsPlayerPawn)
		{
			if (DistanceSq <= BestPlayerDistSq)
			{
				BestPlayerDistSq    = DistanceSq;
				ClosestPlayerTarget = Candidate;
			}
		}
		else if (DistanceSq <= BestAIDistSq)
		{
			BestAIDistSq    = DistanceSq;
			ClosestAITarget = Candidate;
		}
	}

	APawn* ChosenTarget = ClosestPlayerTarget ? ClosestPlayerTarget : ClosestAITarget;
	const bool bWillTriggerExpansion = (ChosenTarget != nullptr) || bAllowSoloExpansion;
	if (bWillTriggerExpansion && Preparation.Presentation.bHandOffCloseupToOpenVFX && !Preparation.ActiveCloseupHandles.IsEmpty())
	{
		TArray<FDomainActiveCloseupHandle>& HandOffList = PendingHandOffCloseups.FindOrAdd(Pawn);
		ReleaseCloseupHandles(HandOffList);
		HandOffList = MoveTemp(Preparation.ActiveCloseupHandles);
	}
	else
	{
		ReleasePreparationPresentation(Preparation, /*bStopVoice=*/!bWillTriggerExpansion);
	}

	if (ChosenTarget)
	{
		for (int32 PrepIdx = Preparations.Num() - 1; PrepIdx >= 0; --PrepIdx)
		{
			if (Preparations[PrepIdx].Pawn == ChosenTarget)
			{
				ReleasePreparationPresentation(Preparations[PrepIdx], true);
				Preparations.RemoveAt(PrepIdx);
			}
		}
		UE_LOGF(LogDomainExpansion, Log, "FinishPreparation triggering single domain: Caster=%ls Target=%ls",
			*GetNameSafe(Pawn), *GetNameSafe(ChosenTarget));
		Trigger(Pawn, Preparation.ExpansionAbility, Pawn, ChosenTarget);
	}
	else if (bAllowSoloExpansion)
	{
		UE_LOGF(LogDomainExpansion, Log, "FinishPreparation triggering solo domain: Caster=%ls", *GetNameSafe(Pawn));
		Trigger(Pawn, Preparation.ExpansionAbility, Pawn, nullptr);
	}
	else
	{
		UE_LOGF(LogDomainExpansion, Log, "FinishPreparation found no valid hostile target within %.1f cm for %ls",
			MatchDistance, *GetNameSafe(Pawn));
	}

	// 若领域能力未能成功接管待交接的特写句柄，立即释放以防镜头残留
	if (TArray<FDomainActiveCloseupHandle>* Unconsumed = PendingHandOffCloseups.Find(Pawn))
	{
		ReleaseCloseupHandles(*Unconsumed);
		PendingHandOffCloseups.Remove(Pawn);
	}
	RefreshComponentTickInterval();
}

int32 UDomainExpansionComponent::BeginDomain(APawn* Self, APawn* Target, const FDomainExpansionSettings& Settings)
{
	UAbilitySystemComponent* SelfASC   = GetASC(Self);
	UAbilitySystemComponent* TargetASC = GetASC(Target);

	const bool bIsClash        = Settings.TargetLevelDefinition != nullptr || Settings.Rules.DomainType == EDomainType::AdversarialClash;
	const bool bHasValidTarget = IsValid(Target);
	const bool bSoloAllowed    = Settings.Rules.bAllowSoloExpansion && !bIsClash;

	if (bDestroyAfterReturn || !GetOwner()->HasAuthority() || !IsValid(Self) || !Self->GetController() || !IsAlive(Self)
	    || Self == Target || GetSessionId(Self) != 0
	    || (!bHasValidTarget && !bSoloAllowed)
	    || (bHasValidTarget && (GetSessionId(Target) != 0 || !IsAlive(Target) || (!Settings.Rules.bAllowNonPlayerTargets && !GetPlayer(Target))))
	    || !Settings.LevelDefinition || Settings.LevelDefinition->ExteriorLevel.IsNull()
	    || !Settings.DomainAttribute.IsValid()
	    || !Settings.InitializeDomainEffect
	    || Settings.InitializeDomainEffect->GetDefaultObject<UGameplayEffect>()->DurationPolicy != EGameplayEffectDurationType::Instant
	    || !SelfASC || !SelfASC->HasAttributeSetForAttribute(Settings.DomainAttribute)
	    || (Settings.TargetLevelDefinition && (!bHasValidTarget || Settings.TargetLevelDefinition->ExteriorLevel.IsNull()
	                                           || !TargetASC || !TargetASC->HasAttributeSetForAttribute(Settings.DomainAttribute))))
	{
		UE_LOGF(LogDomainExpansion, Warning, "BeginDomain validation failed: Self=%ls Target=%ls LevelDef=%ls SoloAllowed=%d",
			*GetNameSafe(Self), *GetNameSafe(Target), *GetNameSafe(Settings.LevelDefinition), bSoloAllowed ? 1 : 0);
		return 0;
	}

	FDomainExpansionSession Session;
	Session.Id                = NextDomainSessionId++;
	Session.Self              = Self;
	Session.Target            = Target;
	Session.bHasInitialTarget = bHasValidTarget;
	Session.SelfASC           = SelfASC;
	Session.TargetASC         = TargetASC;
	Session.Settings          = Settings;
	Session.SelfReturn                 = Self->GetActorTransform();
	Session.TargetReturn               = bHasValidTarget ? Target->GetActorTransform() : Session.SelfReturn;
	Session.InitialSelfMainTransform   = Session.SelfReturn;
	Session.InitialTargetMainTransform = Session.TargetReturn;
	Session.SelfExteriorTransform      = GetExteriorTransform(Self);
	Session.TargetExteriorTransform    = bHasValidTarget ? GetExteriorTransform(Target) : Session.SelfExteriorTransform;
	Session.SelfPlayer                 = GetPlayer(Self);
	Session.TargetPlayer               = bHasValidTarget ? GetPlayer(Target) : nullptr;
	Session.Deadline                   = GetWorld()->GetTimeSeconds() + LoadTimeout;

	const bool bDeferExterior = ShouldDeferExteriorSpawn(Settings);
	bool       bLoaded        = true;
	if (!bDeferExterior)
	{
		bLoaded = SpawnExteriorInstances(Session, false);
	}
	if (bLoaded && !Settings.LevelDefinition->InteriorLevel.IsNull())
	{
		FDomainStreamedInstance& Instance = Session.Instances.AddDefaulted_GetRef();
		Instance.Slot                     = 2;
		Instance.Map                      = Settings.LevelDefinition->InteriorLevel;
		Instance.Transform                = FTransform(InstanceOrigin + FVector(InstanceSpacing * (Session.Id - 1), 0.0, 0.0));
		Instance.Name                     = FString::Printf(TEXT("Domain_%d_2"), Session.Id);
		bool bInteriorLoaded              = false;
		Instance.Level                    = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(
			this, Instance.Map, Instance.Transform, bInteriorLoaded, Instance.Name);
		bLoaded       = bInteriorLoaded && Instance.Level != nullptr;
		Session.Level = Instance.Level;
	}
	if (!bLoaded)
	{
		UE_LOGF(LogDomainExpansion, Error, "BeginDomain failed to load streamed level instances for Session %d", Session.Id);
		for (FDomainStreamedInstance& Instance : Session.Instances)
		{
			if (Instance.Level)
			{
				Instance.Level->SetIsRequestingUnloadAndRemoval(true);
			}
		}
		return 0;
	}

	Session.SelfReturnSource = DomainExpansionInternal::KeepReturnArea(GetWorld(), Session.SelfReturn);
	if (bHasValidTarget)
	{
		Session.TargetReturnSource = DomainExpansionInternal::KeepReturnArea(GetWorld(), Session.TargetReturn);
	}

	const int32 Id = Session.Id;
	Sessions.Add(MoveTemp(Session));
	InstallEffectGuards();

	FDomainExpansionSession& ActiveSession = Sessions.Last();
	if (APlayerController* SelfPC = ActiveSession.SelfPlayer.Get())
	{
		UDomainExpansionClientComponent::GetOrCreate(SelfPC)->ClientTransitionLock(true);
	}
	if (APlayerController* TargetPC = ActiveSession.TargetPlayer.Get())
	{
		UDomainExpansionClientComponent::GetOrCreate(TargetPC)->ClientTransitionLock(true);
	}
	const double Now              = GetWorld()->GetTimeSeconds();
	const bool   bPlayedOpenStage = TriggerTransitionStage(ActiveSession, EDomainTransitionStage::Open, Now);
	AttachHandOffCloseupToSession(ActiveSession, Now, bPlayedOpenStage);
	if (!bPlayedOpenStage && ActiveSession.Level)
	{
		PlayTransitionFadeForParticipants(ActiveSession, true);
	}
	ExecuteDomainCue(SelfASC, DomainGameplayTags::GameplayCue_ShinjukuShowdown_Domain_Open, Self->GetActorLocation(), Self);
	if (bIsClash && TargetASC && bHasValidTarget)
	{
		ExecuteDomainCue(TargetASC, DomainGameplayTags::GameplayCue_ShinjukuShowdown_Domain_Open, Target->GetActorLocation(), Target);
	}

	UpdateViewers(ActiveSession);
	UE_LOGF(LogDomainExpansion, Log, "Session %d loading: Type=%d Self=%ls Target=%ls",
		Id, static_cast<int32>(Settings.Rules.DomainType), *GetNameSafe(Self), *GetNameSafe(Target));
	return Id;
}

bool UDomainExpansionComponent::ShouldDeferExteriorSpawn(const FDomainExpansionSettings& Settings)
{
	return Settings.LevelDefinition != nullptr && !Settings.LevelDefinition->InteriorLevel.IsNull();
}

bool UDomainExpansionComponent::SpawnExteriorInstances(FDomainExpansionSession& Session, bool bSyncViewers)
{
	if (Session.bExteriorSpawned)
	{
		return true;
	}
	if (!Session.Settings.LevelDefinition || Session.Settings.LevelDefinition->ExteriorLevel.IsNull())
	{
		return false;
	}

	const auto LoadSlot = [this, &Session](int32 Slot, const TSoftObjectPtr<UWorld>& Map, const FTransform& Transform)
	{
		FDomainStreamedInstance& Instance = Session.Instances.AddDefaulted_GetRef();
		Instance.Slot                     = Slot;
		Instance.Map                      = Map;
		Instance.Transform                = Transform;
		Instance.Name                     = FString::Printf(TEXT("Domain_%d_%d"), Session.Id, Slot);
		bool bSuccess                     = false;
		Instance.Level                    = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(this, Map, Transform, bSuccess, Instance.Name);
		return bSuccess && Instance.Level != nullptr;
	};

	bool bLoaded = LoadSlot(0, Session.Settings.LevelDefinition->ExteriorLevel, Session.SelfExteriorTransform);
	if (bLoaded && Session.Settings.TargetLevelDefinition && Session.bHasInitialTarget
	    && !Session.Settings.TargetLevelDefinition->ExteriorLevel.IsNull())
	{
		bLoaded = LoadSlot(1, Session.Settings.TargetLevelDefinition->ExteriorLevel, Session.TargetExteriorTransform);
	}
	if (!bLoaded)
	{
		UE_LOGF(LogDomainExpansion, Error, "Session %d failed to spawn exterior instances", Session.Id);
		return false;
	}

	Session.bExteriorSpawned = true;
	if (bSyncViewers)
	{
		UpdateViewers(Session);
	}
	UE_LOGF(LogDomainExpansion, Log, "Session %d spawned exterior instances at SelfExtLoc=(%.1f, %.1f, %.1f)",
		Session.Id,
		Session.SelfExteriorTransform.GetLocation().X,
		Session.SelfExteriorTransform.GetLocation().Y,
		Session.SelfExteriorTransform.GetLocation().Z);
	return true;
}

void UDomainExpansionComponent::UpdateViewers(FDomainExpansionSession& Session)
{
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Player = It->Get();
		if (!Player)
		{
			continue;
		}
		const bool bParticipant = Session.SelfPlayer == Player || Session.TargetPlayer == Player;
		for (FDomainStreamedInstance& Instance : Session.Instances)
		{
			if (Instance.bCollapsed || (Instance.Slot == 2 && !bParticipant) || Instance.Viewers.Contains(Player))
			{
				continue;
			}
			Instance.Viewers.Add(Player);
			UDomainExpansionClientComponent* ClientComp = UDomainExpansionClientComponent::GetOrCreate(Player);
			ClientComp->ClientLoad(Session.Id, Instance.Slot, Instance.Map, Instance.Transform, Instance.Name);
			if (Instance.Slot != 2)
			{
				const float CrackAlpha = FMath::Max(0.0f, Instance.LastSyncedCrackAlpha);
				ClientComp->ClientNotifyExteriorPhase(Session.Id, Instance.Slot, Instance.ExteriorPhase, CrackAlpha);
			}
		}
	}
}

void UDomainExpansionComponent::NotifyExteriorSlotPhase(FDomainExpansionSession& Session, int32 Slot, EDomainExteriorPhase Phase, float CrackAlpha, bool bForceSync)
{
	FDomainStreamedInstance* Instance = Session.Instances.FindByPredicate([Slot](const FDomainStreamedInstance& Item) { return Item.Slot == Slot; });
	if (!Instance || Slot == 2)
	{
		return;
	}

	const float ClampedCrack  = FMath::Clamp(CrackAlpha, 0.0f, 1.0f);
	const bool  bPhaseChanged = Instance->ExteriorPhase != Phase;
	const bool  bCrackChanged = Instance->LastSyncedCrackAlpha < 0.0f || FMath::Abs(Instance->LastSyncedCrackAlpha - ClampedCrack) >= 0.05f;
	if (!bForceSync && !bPhaseChanged && !bCrackChanged)
	{
		return;
	}

	Instance->ExteriorPhase        = Phase;
	Instance->LastSyncedCrackAlpha = ClampedCrack;
	if (Phase == EDomainExteriorPhase::Collapsing || Phase == EDomainExteriorPhase::Collapsed)
	{
		Instance->bCollapsed = true;
	}

	DomainExpansionInternal::ApplyExteriorPhaseToLevel(Instance->Level, Phase, ClampedCrack);

	for (const TWeakObjectPtr<APlayerController>& Viewer : Instance->Viewers)
	{
		if (APlayerController* Player = Viewer.Get())
		{
			UDomainExpansionClientComponent::GetOrCreate(Player)->ClientNotifyExteriorPhase(Session.Id, Slot, Phase, ClampedCrack);
		}
	}
}

void UDomainExpansionComponent::CollapseExteriorSlots(FDomainExpansionSession& Session, int32 SpecificSlot)
{
	for (FDomainStreamedInstance& Instance : Session.Instances)
	{
		if (Instance.Slot == 2)
		{
			continue;
		}
		if (SpecificSlot != INDEX_NONE && Instance.Slot != SpecificSlot)
		{
			continue;
		}
		if (Instance.bCollapsed)
		{
			continue;
		}
		const float CrackAlpha = FMath::Max(0.0f, Instance.LastSyncedCrackAlpha);
		NotifyExteriorSlotPhase(Session, Instance.Slot, EDomainExteriorPhase::Collapsing, CrackAlpha, true);
	}
}

void UDomainExpansionComponent::ApplySureHitImmobilize(FDomainExpansionSession& Session, APawn* TargetPawn)
{
	if (!IsValid(TargetPawn))
	{
		return;
	}
	ClearSureHitImmobilize(Session);

	Session.ImmobilizedTargetPawn = TargetPawn;
	if (UMoverComponent* Mover = TargetPawn->FindComponentByClass<UMoverComponent>())
	{
		Session.ImmobilizedTargetMoveHandle = UMoverMovementLibrary::QueueMaxSpeedScale(Mover, 0.0f);
	}
	if (APlayerController* TargetPC = GetPlayer(TargetPawn))
	{
		UDomainExpansionClientComponent::GetOrCreate(TargetPC)->ClientSetOverloadLock(true);
	}
	UE_LOGF(LogDomainExpansion, Log, "Session %d applied Unlimited Void immobilize to %ls", Session.Id, *GetNameSafe(TargetPawn));
}

void UDomainExpansionComponent::ClearSureHitImmobilize(FDomainExpansionSession& Session)
{
	if (APawn* TargetPawn = Session.ImmobilizedTargetPawn.Get())
	{
		if (Session.ImmobilizedTargetMoveHandle.IsValid())
		{
			if (UMoverComponent* Mover = TargetPawn->FindComponentByClass<UMoverComponent>())
			{
				Mover->CancelModifier(Session.ImmobilizedTargetMoveHandle);
			}
		}
		if (APlayerController* TargetPC = GetPlayer(TargetPawn))
		{
			UDomainExpansionClientComponent::GetOrCreate(TargetPC)->ClientSetOverloadLock(false);
		}
	}
	Session.ImmobilizedTargetMoveHandle.Invalidate();
	Session.ImmobilizedTargetPawn.Reset();
}

void UDomainExpansionComponent::ClearOpenDomainTargets(FDomainExpansionSession& Session)
{
	for (FDomainOpenTargetRecord& Record : Session.OpenDomainTargets)
	{
		RemoveEffects(Record.ASC.Get(), Record.ActiveEffects);
	}
	Session.OpenDomainTargets.Reset();
}

void UDomainExpansionComponent::SliceBuildingsInRadius(FDomainExpansionSession& Session, const FVector& Center)
{
	if (!Session.Settings.Rules.bSliceBuildingsInOpenDomain || Session.Settings.Rules.MaxBuildingSlicesPerPulse <= 0)
	{
		return;
	}

	const double RadiusSq = FMath::Square(static_cast<double>(Session.Settings.Rules.OpenDomainRadiusCm));
	TArray<AActor*> CandidateActors;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		ISliceableTargetInterface* Sliceable = Cast<ISliceableTargetInterface>(Actor);
		if (!Sliceable || !Sliceable->CanBeSliced())
		{
			continue;
		}
		FVector BoundsOrigin;
		FVector BoundsExtent;
		Actor->GetActorBounds(false, BoundsOrigin, BoundsExtent);
		if (FVector::DistSquared2D(Center, BoundsOrigin) <= RadiusSq)
		{
			CandidateActors.Add(Actor);
		}
	}

	if (CandidateActors.IsEmpty())
	{
		return;
	}

	static const float TiltDegreesTable[] = {0.0f, 22.0f, -26.0f, 36.0f, -18.0f, 44.0f};
	const int32        NumToSlice         = FMath::Min(Session.Settings.Rules.MaxBuildingSlicesPerPulse, CandidateActors.Num());
	const int32        StartIndex         = Session.OpenDomainPulseCounter % CandidateActors.Num();

	for (int32 Offset = 0; Offset < NumToSlice; ++Offset)
	{
		AActor*                    Actor     = CandidateActors[(StartIndex + Offset) % CandidateActors.Num()];
		ISliceableTargetInterface* Sliceable = Cast<ISliceableTargetInterface>(Actor);
		if (!Sliceable || !Sliceable->CanBeSliced())
		{
			continue;
		}

		FVector BoundsOrigin;
		FVector BoundsExtent;
		Actor->GetActorBounds(false, BoundsOrigin, BoundsExtent);

		const int32 SeedIndex  = Session.OpenDomainPulseCounter + Offset * 3;
		const float HeightFrac = 0.35f + 0.12f * static_cast<float>(SeedIndex % 4);
		const float CutZ       = BoundsOrigin.Z - BoundsExtent.Z + (2.0f * BoundsExtent.Z) * FMath::Clamp(HeightFrac, 0.25f, 0.80f);

		FVector ToTarget = (BoundsOrigin - Center).GetSafeNormal2D();
		if (ToTarget.IsNearlyZero())
		{
			ToTarget = FVector::ForwardVector;
		}
		const FVector SideAxis   = FVector::CrossProduct(FVector::UpVector, ToTarget).GetSafeNormal();
		const float   TiltRad    = FMath::DegreesToRadians(TiltDegreesTable[SeedIndex % UE_ARRAY_COUNT(TiltDegreesTable)]);
		const FVector PlaneNormal = (FVector::UpVector * FMath::Cos(TiltRad) + SideAxis * FMath::Sin(TiltRad)).GetSafeNormal();
		const FVector CutForward  = (ToTarget - PlaneNormal * FVector::DotProduct(ToTarget, PlaneNormal)).GetSafeNormal();

		const double PlanExtent = FMath::Max(BoundsExtent.Size2D(), 150.0);
		FWorldBoundedSlash Slash;
		Slash.CutOrigin       = FVector(BoundsOrigin.X, BoundsOrigin.Y, CutZ) - CutForward * (PlanExtent + 40.0);
		Slash.PlaneNormal     = PlaneNormal;
		Slash.CutForward      = CutForward;
		Slash.HalfWidthCm     = FMath::Max(Session.Settings.Rules.BuildingSlashHalfWidthCm, static_cast<float>(PlanExtent * 1.25));
		Slash.DepthCm         = FMath::Max(Session.Settings.Rules.BuildingSlashDepthCm, static_cast<float>(PlanExtent * 2.5 + 120.0));
		Slash.ShearSlideSpeed = 220.0f;
		Slash.SeparationSpeed = 60.0f;

		if (Sliceable->TrySubmitWorldSlice(Slash))
		{
			UE_LOGF(LogDomainExpansion, Verbose, "Session %d Malevolent Shrine sliced %ls at Z=%.1f",
				Session.Id, *GetNameSafe(Actor), CutZ);
		}
	}
}

void UDomainExpansionComponent::TickOpenDomain(
	FDomainExpansionSession&                    Session,
	APawn*                                      Caster,
	UAbilitySystemComponent*                    CasterASC,
	const FVector&                              Center,
	const TArray<TSubclassOf<UGameplayEffect>>& ActiveTargetEffects,
	double                                      Now)
{
	if (!IsValid(Caster) || !CasterASC)
	{
		return;
	}

	const double RadiusSq = FMath::Square(static_cast<double>(Session.Settings.Rules.OpenDomainRadiusCm));
	TSet<APawn*> InRangeHostiles;

	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		APawn* Candidate = *It;
		if (!IsValid(Candidate) || Candidate == Caster || !IsAlive(Candidate)
		    || !IsHostileCandidate(GetWorld(), Caster, Candidate) || !CanInteract(Caster, Candidate))
		{
			continue;
		}
		if (FVector::DistSquared(Center, Candidate->GetActorLocation()) <= RadiusSq)
		{
			InRangeHostiles.Add(Candidate);
		}
	}

	// 移除离开范围或死亡目标上的持续领域状态 GE
	for (int32 Index = Session.OpenDomainTargets.Num() - 1; Index >= 0; --Index)
	{
		FDomainOpenTargetRecord& Record = Session.OpenDomainTargets[Index];
		APawn*                   Pawn   = Record.Pawn.Get();
		if (!IsValid(Pawn) || !InRangeHostiles.Contains(Pawn))
		{
			RemoveEffects(Record.ASC.Get(), Record.ActiveEffects);
			Session.OpenDomainTargets.RemoveAt(Index);
		}
	}

	// 为新进入范围的敌方目标施加开放领域持续状态 GE
	for (APawn* Hostile : InRangeHostiles)
	{
		const bool bAlreadyTracked = Session.OpenDomainTargets.ContainsByPredicate(
			[Hostile](const FDomainOpenTargetRecord& Record) { return Record.Pawn == Hostile; });
		if (!bAlreadyTracked)
		{
			if (UAbilitySystemComponent* HostileASC = GetASC(Hostile))
			{
				FDomainOpenTargetRecord& NewRecord = Session.OpenDomainTargets.AddDefaulted_GetRef();
				NewRecord.Pawn                     = Hostile;
				NewRecord.ASC                      = HostileASC;
				ApplyEffects(CasterASC, HostileASC, ActiveTargetEffects, NewRecord.ActiveEffects);
			}
		}
	}

	if (Now < Session.NextOpenDomainPulseTime)
	{
		return;
	}

	Session.NextOpenDomainPulseTime = Now + Session.Settings.Rules.OpenDomainPulseInterval;
	++Session.OpenDomainPulseCounter;

	if (Session.Settings.Rules.OpenDomainPulseDamageEffect)
	{
		const TArray<TSubclassOf<UGameplayEffect>> PulseEffects = {Session.Settings.Rules.OpenDomainPulseDamageEffect};
		for (FDomainOpenTargetRecord& Record : Session.OpenDomainTargets)
		{
			APawn*                   Victim    = Record.Pawn.Get();
			UAbilitySystemComponent* VictimASC = Record.ASC.Get();
			if (!IsValid(Victim) || !VictimASC || !IsAlive(Victim))
			{
				continue;
			}
			TArray<FActiveGameplayEffectHandle> InstantHandles;
			ApplyEffects(CasterASC, VictimASC, PulseEffects, InstantHandles);
			ExecuteDomainCue(VictimASC, DomainGameplayTags::GameplayCue_ShinjukuShowdown_Domain_ShrineSlash,
			                 Victim->GetActorLocation(), Caster);
		}
	}

	SliceBuildingsInRadius(Session, Center);
}

void UDomainExpansionComponent::TickAdversarialClash(FDomainExpansionSession& Session, float DeltaTime, double Now)
{
	// 押合期间宿傩开放领域从外侧持续斩击五条悟黑球结界，折损五条悟的 Domain 维持值并同步黑球裂纹
	if (Session.SelfASC.IsValid() && Session.Settings.Rules.ClashExternalBarrierDrainPerSecond > 0.0f)
	{
		const float ExternalDrain = Session.Settings.Rules.ClashExternalBarrierDrainPerSecond * DeltaTime;
		ApplyDomainDamageDrain(Session.SelfASC.Get(), Session.Settings.DomainAttribute, ExternalDrain, 1.0f);
		const float GojoDomain = Session.SelfASC->GetNumericAttribute(Session.Settings.DomainAttribute);
		const float CrackAlpha = FMath::Clamp(1.0f - (GojoDomain / 100.0f), 0.0f, 1.0f);
		NotifyExteriorSlotPhase(Session, 0, EDomainExteriorPhase::Active, CrackAlpha);
	}

	// 主世界中伏魔御厨子外景（Slot 1）在押合期间也持续切割附近建筑，增强主世界观战反馈
	if (Session.Settings.Rules.bSliceBuildingsInOpenDomain && Now >= Session.NextOpenDomainPulseTime)
	{
		Session.NextOpenDomainPulseTime = Now + Session.Settings.Rules.OpenDomainPulseInterval;
		++Session.OpenDomainPulseCounter;
		if (const FDomainStreamedInstance* ShrineInstance = Session.Instances.FindByPredicate([](const FDomainStreamedInstance& Item) { return Item.Slot == 1; }))
		{
			SliceBuildingsInRadius(Session, ShrineInstance->Transform.GetLocation());
		}
	}

	if (Session.bSelfDomainDepleted || Session.bTargetDomainDepleted)
	{
		ResolveClashOutcome(Session, Now);
	}
}

void UDomainExpansionComponent::ResolveClashOutcome(FDomainExpansionSession& Session, double Now)
{
	const bool bGojoLost   = Session.bSelfDomainDepleted;
	const bool bSukunaLost = Session.bTargetDomainDepleted;

	if (bGojoLost && bSukunaLost)
	{
		Session.ClashWinner = EDomainClashWinner::None;
		UE_LOGF(LogDomainExpansion, Log, "Session %d clash ended in mutual shatter", Session.Id);
		StartReturn(Session);
		return;
	}

	Session.ClashWinner = bSukunaLost ? EDomainClashWinner::Self : EDomainClashWinner::Target;
	UE_LOGF(LogDomainExpansion, Log, "Session %d clash resolved: Winner=%s",
		Session.Id, Session.ClashWinner == EDomainClashWinner::Self ? "Gojo" : "Sukuna");

	if (Session.Settings.Rules.WinnerDominanceDuration <= 0.0f)
	{
		StartReturn(Session);
		return;
	}

	RemoveAttributeListeners(Session);
	RemoveEffects(Session.SelfASC.Get(), Session.SelfEffects);
	RemoveEffects(Session.TargetASC.Get(), Session.TargetEffects);

	if (Session.ClashWinner == EDomainClashWinner::Self)
	{
		// 五条悟胜出：宿傩神龛（Slot 1）消散，无量空处必中立即压制宿傩
		CollapseExteriorSlots(Session, 1);
		ExecuteDomainCue(Session.TargetASC.Get(), DomainGameplayTags::GameplayCue_ShinjukuShowdown_Domain_Shatter,
		                 IsValid(Session.Target) ? Session.Target->GetActorLocation() : FVector::ZeroVector, Session.Self);
		Session.Phase            = EDomainSessionPhase::Dominance;
		Session.DominanceEndTime = Now + Session.Settings.Rules.WinnerDominanceDuration;

		const TArray<TSubclassOf<UGameplayEffect>>& GojoDominanceEffects =
			!Session.Settings.Rules.GojoWinnerTargetEffects.IsEmpty()
				? Session.Settings.Rules.GojoWinnerTargetEffects
				: Session.Settings.TargetGameplayEffect;
		ApplyEffects(Session.SelfASC.Get(), Session.TargetASC.Get(), GojoDominanceEffects, Session.TargetEffects);
		if (Session.Settings.Rules.bImmobilizeTargetOnSureHit)
		{
			ApplySureHitImmobilize(Session, Session.Target);
		}
	}
	else
	{
		// 宿傩胜出：五条悟黑球（Slot 0）碎裂，双方先返回主世界，保留 Slot 1 伏魔御厨子继续压制
		CollapseExteriorSlots(Session, 0);
		ExecuteDomainCue(Session.SelfASC.Get(), DomainGameplayTags::GameplayCue_ShinjukuShowdown_Domain_Shatter,
		                 IsValid(Session.Self) ? Session.Self->GetActorLocation() : FVector::ZeroVector, Session.Target);

		if (Session.bNeedsReturn)
		{
			Session.bPendingSukunaDominanceAfterReturn = true;
			StartReturn(Session);
		}
		else
		{
			Session.Phase                   = EDomainSessionPhase::Dominance;
			Session.DominanceEndTime        = Now + Session.Settings.Rules.WinnerDominanceDuration;
			Session.NextOpenDomainPulseTime = Now;
		}
	}
}

void UDomainExpansionComponent::ApplySessionEndEffectsAndBurnout(FDomainExpansionSession& Session)
{
	if (!Session.bEntered)
	{
		return;
	}

	TArray<FActiveGameplayEffectHandle> EndEffects;
	ApplyEffects(Session.SelfASC.Get(), Session.SelfASC.Get(), Session.Settings.EndSelfGameplayEffect, EndEffects);
	if (Session.TargetASC.IsValid())
	{
		ApplyEffects(Session.SelfASC.Get(), Session.TargetASC.Get(), Session.Settings.EndTargetGameplayEffect, EndEffects);
	}

	if (!Session.Settings.Rules.BurnoutTagsOnEnd.IsEmpty())
	{
		if (UYanTechniqueComponent* SelfTechnique = UYanTechniqueComponent::Get(Session.Self))
		{
			SelfTechnique->ScheduleBurnout(Session.Settings.Rules.BurnoutTagsOnEnd);
		}
		if (Session.Settings.TargetLevelDefinition != nullptr)
		{
			if (UYanTechniqueComponent* TargetTechnique = UYanTechniqueComponent::Get(Session.Target))
			{
				TargetTechnique->ScheduleBurnout(Session.Settings.Rules.BurnoutTagsOnEnd);
			}
		}
	}
}

void UDomainExpansionComponent::PlayTransitionFadeForParticipants(const FDomainExpansionSession& Session, bool bFadeToColor)
{
	const float FadeDuration = Session.Settings.Rules.TransitionFadeDuration;
	if (FadeDuration <= 0.0f)
	{
		return;
	}
	for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
	{
		if (Player)
		{
			UDomainExpansionClientComponent::GetOrCreate(Player)->ClientPlayTransitionFade(
				bFadeToColor, FadeDuration, Session.Settings.Rules.TransitionFadeColor);
		}
	}
}

void UDomainExpansionComponent::ClientReady(APlayerController* Player, int32 SessionId, int32 Slot, bool bSuccess, bool bReturned)
{
	FDomainExpansionSession* Session = Sessions.FindByPredicate([SessionId](const FDomainExpansionSession& Item) { return Item.Id == SessionId; });
	if (!Session)
	{
		return;
	}
	if (bReturned)
	{
		if (Session->Phase == EDomainSessionPhase::Returning && Session->bReturnConfirmationRequested)
		{
			Session->bSelfReturned   |= bSuccess && Session->SelfPlayer == Player;
			Session->bTargetReturned |= bSuccess && Session->TargetPlayer == Player;
		}
		return;
	}
	FDomainStreamedInstance* Instance = Session->Instances.FindByPredicate([Slot](const FDomainStreamedInstance& Item) { return Item.Slot == Slot; });
	if (!Instance || !Instance->Viewers.Contains(Player))
	{
		return;
	}
	if (bSuccess)
	{
		Instance->Ready.Add(Player);
	}
	else if (Session->SelfPlayer == Player || Session->TargetPlayer == Player)
	{
		StartReturn(*Session);
	}
}

void UDomainExpansionComponent::RemoveAttributeListeners(FDomainExpansionSession& Session)
{
	if (Session.SelfASC.IsValid())
	{
		if (Session.SelfAttributeDelegate.IsValid())
		{
			Session.SelfASC->GetGameplayAttributeValueChangeDelegate(Session.Settings.DomainAttribute).Remove(Session.SelfAttributeDelegate);
			Session.SelfAttributeDelegate.Reset();
		}
		if (Session.SelfHealthDelegate.IsValid())
		{
			Session.SelfASC->GetGameplayAttributeValueChangeDelegate(UYanHealthSet::GetHealthAttribute()).Remove(Session.SelfHealthDelegate);
			Session.SelfHealthDelegate.Reset();
		}
	}
	if (Session.TargetASC.IsValid())
	{
		if (Session.TargetAttributeDelegate.IsValid())
		{
			Session.TargetASC->GetGameplayAttributeValueChangeDelegate(Session.Settings.DomainAttribute).Remove(Session.TargetAttributeDelegate);
			Session.TargetAttributeDelegate.Reset();
		}
		if (Session.TargetHealthDelegate.IsValid())
		{
			Session.TargetASC->GetGameplayAttributeValueChangeDelegate(UYanHealthSet::GetHealthAttribute()).Remove(Session.TargetHealthDelegate);
			Session.TargetHealthDelegate.Reset();
		}
	}
}

void UDomainExpansionComponent::ActivateSession(FDomainExpansionSession& Session)
{
	Session.bEntered                = true;
	Session.Phase                   = EDomainSessionPhase::Active;
	Session.NextOpenDomainPulseTime = GetWorld()->GetTimeSeconds();

	// 双方均已抵达独立领域内景后，再在主世界生成外部黑球/结界并同步给全部客户端。
	if (!Session.bExteriorSpawned && Session.Settings.LevelDefinition && !Session.Settings.LevelDefinition->ExteriorLevel.IsNull())
	{
		SpawnExteriorInstances(Session, true);
	}

	TArray<FActiveGameplayEffectHandle>        InitialEffects;
	const TArray<TSubclassOf<UGameplayEffect>> Initial = {Session.Settings.InitializeDomainEffect};
	ApplyEffects(Session.SelfASC.Get(), Session.SelfASC.Get(), Initial, InitialEffects);
	if (Session.Settings.TargetLevelDefinition && Session.TargetASC.IsValid())
	{
		ApplyEffects(Session.TargetASC.Get(), Session.TargetASC.Get(), Initial, InitialEffects);
	}

	const auto BindDomainDepletion = [this, Id = Session.Id](UAbilitySystemComponent* ASC, FGameplayAttribute Attribute, bool bIsSelf)
	{
		return ASC->GetGameplayAttributeValueChangeDelegate(Attribute).AddWeakLambda(
			this,
			[this, Id, bIsSelf](const FOnAttributeChangeData& Data)
			{
				if (Data.NewValue <= 0.0f)
				{
					if (FDomainExpansionSession* Active = Sessions.FindByPredicate([Id](const FDomainExpansionSession& Item) { return Item.Id == Id; }))
					{
						if (bIsSelf)
						{
							Active->bSelfDomainDepleted = true;
						}
						else
						{
							Active->bTargetDomainDepleted = true;
						}
					}
				}
			});
	};

	const auto BindHealthDrain = [this, Id = Session.Id](UAbilitySystemComponent* ASC, FGameplayAttribute DomainAttr, float Ratio)
	{
		if (!ASC || Ratio <= 0.0f || !ASC->HasAttributeSetForAttribute(UYanHealthSet::GetHealthAttribute()))
		{
			return FDelegateHandle();
		}
		return ASC->GetGameplayAttributeValueChangeDelegate(UYanHealthSet::GetHealthAttribute()).AddWeakLambda(
			this,
			[this, Id, DomainAttr, Ratio, WeakASC = TWeakObjectPtr<UAbilitySystemComponent>(ASC)](const FOnAttributeChangeData& Data)
			{
				const float HealthLoss = Data.OldValue - Data.NewValue;
				if (HealthLoss > KINDA_SMALL_NUMBER && WeakASC.IsValid())
				{
					if (const FDomainExpansionSession* Active = Sessions.FindByPredicate([Id](const FDomainExpansionSession& Item) { return Item.Id == Id; }))
					{
						if (Active->Phase == EDomainSessionPhase::Active)
						{
							ApplyDomainDamageDrain(WeakASC.Get(), DomainAttr, HealthLoss, Ratio);
						}
					}
				}
			});
	};

	Session.SelfAttributeDelegate = BindDomainDepletion(Session.SelfASC.Get(), Session.Settings.DomainAttribute, true);
	Session.SelfHealthDelegate    = BindHealthDrain(Session.SelfASC.Get(), Session.Settings.DomainAttribute, Session.Settings.Rules.DamageToDomainDrainRatio);

	if (Session.Settings.TargetLevelDefinition && Session.TargetASC.IsValid())
	{
		Session.TargetAttributeDelegate = BindDomainDepletion(Session.TargetASC.Get(), Session.Settings.DomainAttribute, false);
		Session.TargetHealthDelegate    = BindHealthDrain(Session.TargetASC.Get(), Session.Settings.DomainAttribute, Session.Settings.Rules.DamageToDomainDrainRatio);
	}

	Session.bSelfDomainDepleted   = Session.SelfASC->GetNumericAttribute(Session.Settings.DomainAttribute) <= 0.0f;
	Session.bTargetDomainDepleted = Session.Settings.TargetLevelDefinition != nullptr && Session.TargetASC.IsValid()
	                                && Session.TargetASC->GetNumericAttribute(Session.Settings.DomainAttribute) <= 0.0f;

	if (APlayerController* SelfPC = Session.SelfPlayer.Get())
	{
		UDomainExpansionClientComponent::GetOrCreate(SelfPC)->ClientTransitionLock(false);
	}
	if (APlayerController* TargetPC = Session.TargetPlayer.Get())
	{
		UDomainExpansionClientComponent::GetOrCreate(TargetPC)->ClientTransitionLock(false);
	}
	if (!Session.bOpenPresentationTriggered && Session.Level)
	{
		PlayTransitionFadeForParticipants(Session, false);
	}

	ApplyEffects(Session.SelfASC.Get(), Session.SelfASC.Get(), Session.Settings.SelfGameplayEffect, Session.SelfEffects);

	if (Session.Settings.Rules.DomainType == EDomainType::OpenBarrier)
	{
		const FDomainStreamedInstance* ShrineInstance = Session.Instances.FindByPredicate([](const FDomainStreamedInstance& Item) { return Item.Slot == 0; });
		const FVector                  ShrineCenter   = ShrineInstance
			                                                ? ShrineInstance->Transform.GetLocation()
			                                                : (IsValid(Session.Self) ? Session.Self->GetActorLocation() : FVector::ZeroVector);
		TickOpenDomain(Session, Session.Self, Session.SelfASC.Get(), ShrineCenter, Session.Settings.TargetGameplayEffect, GetWorld()->GetTimeSeconds());
	}
	else if (Session.TargetASC.IsValid())
	{
		ApplyEffects(Session.SelfASC.Get(), Session.TargetASC.Get(), Session.Settings.TargetGameplayEffect, Session.TargetEffects);
		if (Session.Settings.Rules.DomainType == EDomainType::ClosedBarrier && Session.Settings.Rules.bImmobilizeTargetOnSureHit)
		{
			ApplySureHitImmobilize(Session, Session.Target);
		}
	}

	UE_LOGF(LogDomainExpansion, Log, "Session %d active (Type=%d)", Session.Id, static_cast<int32>(Session.Settings.Rules.DomainType));
}

void UDomainExpansionComponent::StartReturn(FDomainExpansionSession& Session)
{
	if (Session.Phase == EDomainSessionPhase::Returning)
	{
		return;
	}

	RemoveAttributeListeners(Session);
	ClearSureHitImmobilize(Session);
	ClearOpenDomainTargets(Session);

	if (!Session.bNeedsReturn)
	{
		Session.SelfReturn   = IsValid(Session.Self) ? Session.Self->GetActorTransform() : Session.SelfReturn;
		Session.TargetReturn = IsValid(Session.Target) ? Session.Target->GetActorTransform() : Session.TargetReturn;
	}

	// 返程开始时立即坍塌将要卸载的外部结界（同步关闭碰撞），防止 ReturnPawn 被黑球或神龛阻挡。
	if (Session.bPendingSukunaDominanceAfterReturn)
	{
		CollapseExteriorSlots(Session, 0);
	}
	else
	{
		CollapseExteriorSlots(Session, INDEX_NONE);
	}

	// 按离开领域前双方在独立内景中的当前站位与朝向逆向映射主世界安全落点
	ReleaseSessionOpenCloseup(Session);
	UpdateDynamicReturnTransformsFromInterior(Session);

	const double Now                   = GetWorld()->GetTimeSeconds();
	const bool   bUseClosePresentation = !bDestroyAfterReturn && Session.Settings.Rules.ClosePresentation.bEnabled;

	Session.Phase                        = EDomainSessionPhase::Returning;
	Session.ReturnNotBefore              = Now + 1.0;
	Session.ClosePresentationEndTime     = 0.0;
	Session.bReturnConfirmationRequested = false;
	Session.bSelfReturned                = false;
	Session.bTargetReturned              = false;

	for (APawn* Pawn : {Session.Self.Get(), Session.Target.Get()})
	{
		if (APlayerController* Player = GetPlayer(Pawn))
		{
			UDomainExpansionClientComponent::GetOrCreate(Player)->ClientTransitionLock(true);
		}
	}

	if (Session.bNeedsReturn && !bUseClosePresentation)
	{
		PlayTransitionFadeForParticipants(Session, true);
	}

	bool bAttemptedReturn = false;
	if (Session.bNeedsReturn && DomainExpansionInternal::ReturnAreaReady(Session.SelfReturnSource))
	{
		ReturnPawn(Session.Self, Session.SelfReturn);
		bAttemptedReturn = true;
	}
	if (Session.bNeedsReturn && IsValid(Session.Target) && DomainExpansionInternal::ReturnAreaReady(Session.TargetReturnSource))
	{
		ReturnPawn(Session.Target, Session.TargetReturn);
		bAttemptedReturn = true;
	}
	Session.NextReturnAttempt = bAttemptedReturn ? (Now + 1.0) : 0.0;

	RemoveEffects(Session.SelfASC.Get(), Session.SelfEffects);
	RemoveEffects(Session.TargetASC.Get(), Session.TargetEffects);

	// 结束阶段演出仅在离开独立领域关卡回到主世界后触发
	const bool bReturnedToMain = !Session.bNeedsReturn
	                           || (DomainExpansionInternal::AtDestination(Session.Self, Session.SelfReturn)
	                               && (!Session.bHasInitialTarget || DomainExpansionInternal::AtDestination(Session.Target, Session.TargetReturn)));
	if (bReturnedToMain)
	{
		TryTriggerPostReturnClosePresentation(Session, Now);
	}
	RefreshComponentTickInterval();

	UE_LOGF(LogDomainExpansion, Log, "Session %d returning (PendingSukunaDominance=%d UseClosePresentation=%d ReturnedImmediately=%d)",
		Session.Id, Session.bPendingSukunaDominanceAfterReturn ? 1 : 0, bUseClosePresentation ? 1 : 0, bReturnedToMain ? 1 : 0);
}

void UDomainExpansionComponent::EndDomain(int32 SessionId)
{
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	for (FDomainExpansionSession& Session : Sessions)
	{
		if (Session.Id == SessionId)
		{
			Session.bPendingSukunaDominanceAfterReturn = false;
			StartReturn(Session);
			return;
		}
	}
}

void UDomainExpansionComponent::InstallEffectGuards()
{
	for (TActorIterator<APawn> It(GetWorld()); It; ++It)
	{
		UAbilitySystemComponent* ASC = GetASC(*It);
		if (!ASC || EffectGuards.Contains(ASC))
		{
			continue;
		}
		FGameplayEffectApplicationQuery Query;
		Query.BindWeakLambda(
			this,
			[this, WeakASC = TWeakObjectPtr<UAbilitySystemComponent>(ASC)](const FActiveGameplayEffectsContainer&, const FGameplayEffectSpec& Spec)
			{
				UAbilitySystemComponent* Source      = Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent();
				AActor*                  SourceActor = Source ? Source->GetAvatarActor() : Spec.GetContext().GetEffectCauser();
				return !WeakASC.IsValid() || CanInteract(SourceActor, WeakASC->GetAvatarActor());
			});
		EffectGuards.Add(ASC, Query.GetHandle());
		ASC->GameplayEffectApplicationQueries.Add(Query);
	}
}

void UDomainExpansionComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	bool         bPreparationListChanged = false;
	for (int32 PrepIdx = Preparations.Num() - 1; PrepIdx >= 0; --PrepIdx)
	{
		FDomainPreparation& Prep = Preparations[PrepIdx];
		if (!IsValid(Prep.Pawn) || !IsAlive(Prep.Pawn))
		{
			ReleasePreparationPresentation(Prep, true);
			Preparations.RemoveAt(PrepIdx);
			bPreparationListChanged = true;
			continue;
		}
		TickPreparationPresentation(Prep, Now);
	}
	if (bPreparationListChanged)
	{
		RefreshComponentTickInterval();
	}

	if (!Sessions.IsEmpty())
	{
		InstallEffectGuards();
	}

	TArray<int32> Finished;

	for (FDomainExpansionSession& Session : Sessions)
	{
		if (Session.bHasOpenCloseupHold && Now >= Session.OpenCloseupEndTime)
		{
			ReleaseSessionOpenCloseup(Session);
			RefreshComponentTickInterval();
		}
		const bool bSelfInvalid   = !IsValid(Session.Self) || !Session.Self->GetController() || !IsAlive(Session.Self);
		const bool bTargetInvalid = Session.bHasInitialTarget
		                            && (!IsValid(Session.Target) || !IsAlive(Session.Target));
		if ((bSelfInvalid || bTargetInvalid) && Session.Phase != EDomainSessionPhase::Returning)
		{
			Session.bPendingSukunaDominanceAfterReturn = false;
			StartReturn(Session);
		}
		if (Session.Phase != EDomainSessionPhase::Returning)
		{
			UpdateViewers(Session);
		}

		if (Session.Phase == EDomainSessionPhase::Loading)
		{
			bool bReady = DomainExpansionInternal::ReturnAreaReady(Session.SelfReturnSource)
			              && (!Session.bHasInitialTarget || DomainExpansionInternal::ReturnAreaReady(Session.TargetReturnSource));
			for (const FDomainStreamedInstance& Instance : Session.Instances)
			{
				bReady &= Instance.Level != nullptr && Instance.Level->IsLevelVisible();
				if (Session.SelfPlayer.IsValid())
				{
					bReady &= Instance.Ready.Contains(Session.SelfPlayer);
				}
				if (Session.TargetPlayer.IsValid())
				{
					bReady &= Instance.Ready.Contains(Session.TargetPlayer);
				}
			}

			const bool bOpenPresentationFinished = !Session.bOpenPresentationTriggered || Now >= Session.OpenTransitionReadyTime;

			if (Now > Session.Deadline)
			{
				UE_LOGF(LogDomainExpansion, Warning, "Session %d timed out during Loading", Session.Id);
				StartReturn(Session);
			}
			else if (bReady && bOpenPresentationFinished)
			{
				if (!Session.Level)
				{
					ActivateSession(Session);
				}
				else if (!FindInteriorAnchor(Session.Level, Session.InteriorAnchor))
				{
					UE_LOGF(LogDomainExpansion, Error, "Session %d missing required ADomainEntryPoint actors in interior level", Session.Id);
					StartReturn(Session);
				}
				else
				{
					// 以即将进入内景前双方在主世界的实时站位与朝向作为映射基准
					const FTransform PreSelfTransform = IsValid(Session.Self) ? Session.Self->GetActorTransform() : Session.InitialSelfMainTransform;
					const FTransform PreTargetTransform = (Session.bHasInitialTarget && IsValid(Session.Target))
						                                      ? Session.Target->GetActorTransform()
						                                      : PreSelfTransform;

					Session.InitialSelfMainTransform   = PreSelfTransform;
					Session.InitialTargetMainTransform = PreTargetTransform;
					Session.SelfReturn                 = PreSelfTransform;
					Session.TargetReturn               = PreTargetTransform;
					if (IsValid(Session.Self))
					{
						Session.SelfExteriorTransform = GetExteriorTransform(Session.Self);
					}
					if (Session.bHasInitialTarget && IsValid(Session.Target))
					{
						Session.TargetExteriorTransform = GetExteriorTransform(Session.Target);
					}

					ComputeInteriorEntryTransforms(
						PreSelfTransform,
						PreTargetTransform,
						Session.bHasInitialTarget && IsValid(Session.Target),
						Session.InteriorAnchor,
						Session.Settings.Rules.MaxInteriorEntryRadiusCm,
						Session.MainWorldAnchor,
						Session.SelfEntry,
						Session.TargetEntry);
					Session.bHasSpatialAnchors = true;

					Session.SelfReturnSource->SetActorTransform(Session.SelfReturn);
					if (Session.TargetReturnSource)
					{
						Session.TargetReturnSource->SetActorTransform(Session.TargetReturn);
					}
					const bool bReturnAreasLoaded = DomainExpansionInternal::ReturnAreaReady(Session.SelfReturnSource)
					                                && (!Session.bHasInitialTarget || DomainExpansionInternal::ReturnAreaReady(Session.TargetReturnSource));
					if (bReturnAreasLoaded)
					{
						Session.bNeedsReturn = true;
						Session.Phase        = EDomainSessionPhase::Entering;
						Session.Deadline     = Now + 5.0;
						MovePawn(Session.Self, Session.SelfEntry);
						if (Session.bHasInitialTarget)
						{
							MovePawn(Session.Target, Session.TargetEntry);
						}
					}
				}
			}
		}
		else if (Session.Phase == EDomainSessionPhase::Entering)
		{
			const bool bBothArrived = DomainExpansionInternal::AtDestination(Session.Self, Session.SelfEntry)
			                          && (!Session.bHasInitialTarget || DomainExpansionInternal::AtDestination(Session.Target, Session.TargetEntry));
			if (bBothArrived)
			{
				ActivateSession(Session);
			}
			else if (Now > Session.Deadline)
			{
				UE_LOGF(LogDomainExpansion, Warning, "Session %d timed out during Entering teleport", Session.Id);
				StartReturn(Session);
			}
		}
		else if (Session.Phase == EDomainSessionPhase::Active)
		{
			if (Session.Settings.Rules.DomainType == EDomainType::AdversarialClash || Session.Settings.TargetLevelDefinition != nullptr)
			{
				TickAdversarialClash(Session, DeltaTime, Now);
			}
			else if (Session.bSelfDomainDepleted)
			{
				StartReturn(Session);
			}
			else if (Session.Settings.Rules.DomainType == EDomainType::OpenBarrier)
			{
				const FDomainStreamedInstance* ShrineInstance = Session.Instances.FindByPredicate([](const FDomainStreamedInstance& Item) { return Item.Slot == 0; });
				const FVector                  ShrineCenter   = ShrineInstance
					                                                ? ShrineInstance->Transform.GetLocation()
					                                                : (IsValid(Session.Self) ? Session.Self->GetActorLocation() : FVector::ZeroVector);
				TickOpenDomain(Session, Session.Self, Session.SelfASC.Get(), ShrineCenter, Session.Settings.TargetGameplayEffect, Now);
			}
		}
		else if (Session.Phase == EDomainSessionPhase::Dominance)
		{
			if (Now >= Session.DominanceEndTime)
			{
				StartReturn(Session);
			}
			else if (Session.ClashWinner == EDomainClashWinner::Target)
			{
				const FDomainStreamedInstance* ShrineInstance = Session.Instances.FindByPredicate([](const FDomainStreamedInstance& Item) { return Item.Slot == 1; });
				const FVector                  ShrineCenter   = ShrineInstance
					                                                ? ShrineInstance->Transform.GetLocation()
					                                                : (IsValid(Session.Target) ? Session.Target->GetActorLocation() : FVector::ZeroVector);
				const TArray<TSubclassOf<UGameplayEffect>>& DominanceEffects =
					!Session.Settings.Rules.SukunaWinnerTargetEffects.IsEmpty()
						? Session.Settings.Rules.SukunaWinnerTargetEffects
						: Session.Settings.TargetGameplayEffect;
				TickOpenDomain(Session, Session.Target, Session.TargetASC.Get(), ShrineCenter, DominanceEffects, Now);
			}
		}

		if (Session.Phase == EDomainSessionPhase::Returning)
		{
			// 若延迟生成的外部结界恰在返程期间完成流送加载，持续补发坍塌状态确保立即关闭碰撞并溶解。
			for (const FDomainStreamedInstance& Instance : Session.Instances)
			{
				if (Instance.Slot != 2 && Instance.bCollapsed && Instance.Level)
				{
					DomainExpansionInternal::ApplyExteriorPhaseToLevel(
						Instance.Level, EDomainExteriorPhase::Collapsing, FMath::Max(0.0f, Instance.LastSyncedCrackAlpha));
				}
			}

			const bool bReturnedToMain = !Session.bNeedsReturn
			                           || (DomainExpansionInternal::AtDestination(Session.Self, Session.SelfReturn)
			                               && (!Session.bHasInitialTarget || DomainExpansionInternal::AtDestination(Session.Target, Session.TargetReturn)));
			if (bReturnedToMain)
			{
				TryTriggerPostReturnClosePresentation(Session, Now);
			}

			const bool bClosePresentationReady = !Session.bClosePresentationTriggered || Now >= Session.ClosePresentationEndTime;
			if (bClosePresentationReady && Now >= Session.ReturnNotBefore && bReturnedToMain)
			{
				if (!Session.bReturnConfirmationRequested)
				{
					Session.bReturnConfirmationRequested = true;
					const int32 SlotToUnload             = Session.bPendingSukunaDominanceAfterReturn ? 2 : INDEX_NONE;
					for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
					{
						if (Player)
						{
							UDomainExpansionClientComponent* ClientComp = UDomainExpansionClientComponent::GetOrCreate(Player);
							ClientComp->ClientUnload(Session.Id,
							                         Session.bNeedsReturn,
							                         Player == Session.SelfPlayer ? Session.SelfReturn : Session.TargetReturn,
							                         SlotToUnload);
							if (Session.bPendingSukunaDominanceAfterReturn)
							{
								ClientComp->ClientUnload(Session.Id, false, FTransform::Identity, 0);
							}
						}
					}
				}
				if ((Session.SelfPlayer.IsValid() && !Session.bSelfReturned) || (Session.TargetPlayer.IsValid() && !Session.bTargetReturned))
				{
					continue;
				}

				// 宿傩押合胜出：已返抵主世界，仅卸载黑球(Slot 0)与内景(Slot 2)，保留神龛(Slot 1)进入压制阶段
				if (Session.bPendingSukunaDominanceAfterReturn)
				{
					Session.bPendingSukunaDominanceAfterReturn = false;
					Session.bNeedsReturn                       = false;
					Session.Level                              = nullptr;
					for (int32 InstIdx = Session.Instances.Num() - 1; InstIdx >= 0; --InstIdx)
					{
						FDomainStreamedInstance& Instance = Session.Instances[InstIdx];
						if (ShouldUnloadInstanceNow(Session, Instance) && Instance.Slot != 1)
						{
							for (const TWeakObjectPtr<APlayerController>& Viewer : Instance.Viewers)
							{
								if (Viewer.IsValid() && Viewer != Session.SelfPlayer && Viewer != Session.TargetPlayer)
								{
									UDomainExpansionClientComponent::GetOrCreate(Viewer.Get())->ClientUnload(Session.Id, false, FTransform::Identity, Instance.Slot);
								}
							}
							if (Instance.Level)
							{
								Instance.Level->SetIsRequestingUnloadAndRemoval(true);
							}
							Session.Instances.RemoveAt(InstIdx);
						}
					}
					for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
					{
						if (Player)
						{
							UDomainExpansionClientComponent::GetOrCreate(Player)->ClientTransitionLock(false);
						}
					}
					if (!Session.bClosePresentationTriggered)
					{
						PlayTransitionFadeForParticipants(Session, false);
					}
					Session.Phase                   = EDomainSessionPhase::Dominance;
					Session.DominanceEndTime        = Now + Session.Settings.Rules.WinnerDominanceDuration;
					Session.NextOpenDomainPulseTime = Now;
					UE_LOGF(LogDomainExpansion, Log, "Session %d entered Sukuna main-world Dominance phase", Session.Id);
					continue;
				}

				ApplySessionEndEffectsAndBurnout(Session);

				for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
				{
					if (Player)
					{
						UDomainExpansionClientComponent::GetOrCreate(Player)->ClientTransitionLock(false);
					}
				}
				if (!Session.bClosePresentationTriggered && Session.bNeedsReturn)
				{
					PlayTransitionFadeForParticipants(Session, false);
				}
				if (Session.SelfReturnSource)
				{
					Session.SelfReturnSource->Destroy();
					Session.SelfReturnSource = nullptr;
				}
				if (Session.TargetReturnSource)
				{
					Session.TargetReturnSource->Destroy();
					Session.TargetReturnSource = nullptr;
				}
				for (FDomainStreamedInstance& Instance : Session.Instances)
				{
					for (const TWeakObjectPtr<APlayerController>& Viewer : Instance.Viewers)
					{
						if (Viewer.IsValid() && Viewer != Session.SelfPlayer && Viewer != Session.TargetPlayer)
						{
							UDomainExpansionClientComponent::GetOrCreate(Viewer.Get())->ClientUnload(Session.Id, false, FTransform::Identity, INDEX_NONE);
						}
					}
					if (Instance.Level)
					{
						Instance.Level->SetIsRequestingUnloadAndRemoval(true);
					}
				}
				Finished.Add(Session.Id);
			}
			else if (Session.bNeedsReturn && !bReturnedToMain && Now >= Session.NextReturnAttempt)
			{
				// 返回失败时保留领域碰撞，不能把尚未离开的角色留在被卸载的场景中。
				Session.NextReturnAttempt = Now + 1.0;
				if (DomainExpansionInternal::ReturnAreaReady(Session.SelfReturnSource) && !DomainExpansionInternal::AtDestination(Session.Self, Session.SelfReturn))
				{
					ReturnPawn(Session.Self, Session.SelfReturn);
				}
				if (Session.bHasInitialTarget && DomainExpansionInternal::ReturnAreaReady(Session.TargetReturnSource)
				    && !DomainExpansionInternal::AtDestination(Session.Target, Session.TargetReturn))
				{
					ReturnPawn(Session.Target, Session.TargetReturn);
				}
			}
		}
	}

	for (int32 Id : Finished)
	{
		UE_LOGF(LogDomainExpansion, Log, "Session %d finished", Id);
		Sessions.RemoveAll([Id](const FDomainExpansionSession& Session) { return Session.Id == Id; });
		OnSessionFinished.Broadcast(Id);
	}
	if (!Finished.IsEmpty())
	{
		RefreshComponentTickInterval();
	}
	if (bDestroyAfterReturn && Sessions.IsEmpty())
	{
		Super::DestroyComponent(bPromoteChildrenOnDestroy);
	}
}

void UDomainExpansionComponent::DestroyComponent(bool bPromoteChildren)
{
	if (GetWorld() && !GetWorld()->bIsTearingDown && GetOwner() && !GetOwner()->IsActorBeingDestroyed()
	    && GetOwner()->HasAuthority() && !Sessions.IsEmpty())
	{
		if (!bDestroyAfterReturn)
		{
			bDestroyAfterReturn       = true;
			bPromoteChildrenOnDestroy = bPromoteChildren;
			for (FDomainPreparation& Prep : Preparations)
			{
				ReleasePreparationPresentation(Prep, true);
			}
			Preparations.Reset();
			ClearAllPendingHandOffCloseups();
			Reserved.Reset();
			// GameFeature 可在返回完成前重新激活，释放原组件名以免新实例回收此对象。
			Rename(*MakeUniqueObjectName(GetOwner(), GetClass(), TEXT("DomainReturning")).ToString(),
			       nullptr,
			       REN_DontCreateRedirectors | REN_NonTransactional);
			for (FDomainExpansionSession& Session : Sessions)
			{
				Session.bPendingSukunaDominanceAfterReturn = false;
				StartReturn(Session);
			}
		}
		return;
	}
	Super::DestroyComponent(bPromoteChildren);
}

void UDomainExpansionComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	for (FDomainPreparation& Prep : Preparations)
	{
		ReleasePreparationPresentation(Prep, true);
	}
	Preparations.Reset();
	ClearAllPendingHandOffCloseups();

	for (auto& Pair : EffectGuards)
	{
		if (UAbilitySystemComponent* ASC = Pair.Key.Get())
		{
			ASC->GameplayEffectApplicationQueries.RemoveAll([Handle = Pair.Value](const FGameplayEffectApplicationQuery& Query) { return Query.GetHandle() == Handle; });
		}
	}
	for (FDomainExpansionSession& Session : Sessions)
	{
		ReleaseSessionOpenCloseup(Session);
		RemoveAttributeListeners(Session);
		ClearSureHitImmobilize(Session);
		ClearOpenDomainTargets(Session);
		RemoveEffects(Session.SelfASC.Get(), Session.SelfEffects);
		RemoveEffects(Session.TargetASC.Get(), Session.TargetEffects);
		for (AActor* Anchor : {Session.SelfReturnSource.Get(), Session.TargetReturnSource.Get()})
		{
			if (Anchor)
			{
				Anchor->Destroy();
			}
		}
		for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
		{
			if (Player)
			{
				UDomainExpansionClientComponent* ClientComp = UDomainExpansionClientComponent::GetOrCreate(Player);
				ClientComp->ClientTransitionLock(false);
				ClientComp->ClientStopShadowFilter(true);
			}
		}
		for (FDomainStreamedInstance& Instance : Session.Instances)
		{
			for (const TWeakObjectPtr<APlayerController>& Viewer : Instance.Viewers)
			{
				if (Viewer.IsValid())
				{
					UDomainExpansionClientComponent::GetOrCreate(Viewer.Get())->ClientUnload(Session.Id, false, FTransform::Identity, INDEX_NONE);
				}
			}
			if (Instance.Level)
			{
				Instance.Level->SetIsRequestingUnloadAndRemoval(true);
			}
		}
	}
	Super::EndPlay(Reason);
}
