#include "Domain/DomainExpansionComponent.h"
#include "Domain/LevelInstanceDefinition.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Components/SceneComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "MoverComponent.h"
#include "MoverEffect/YanTeleportEffect.h"
#include "NativeGameplayTags.h"
#include "ModularTeamSubsystem.h"
#include "AttributeSets/YanHealthSet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DomainExpansionComponent)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_DomainStart, "Event.ShinjukuShowdown.Domain.Start");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_PreGojo, "PreDomainExpansion.Gojo");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_PreSukuna, "PreDomainExpansion.Sukuna");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_DomainInput, "InputTag.ShinjukuShowdown.Domain.Expand");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_DomainGojoInput, "InputTag.ShinjukuShowdown.Domain.Gojo");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_DomainSukunaInput, "InputTag.ShinjukuShowdown.Domain.Sukuna");
DEFINE_LOG_CATEGORY_STATIC(LogDomainExpansion, Log, All);

namespace
{
    int32 NextDomainSessionId = 1;

    FTransform GetExteriorTransform(const APawn* Pawn)
    {
        const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn->GetRootComponent());
        const FVector FeetLocation = Capsule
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

    bool AtDestination(APawn* Pawn, const FTransform& Destination)
    {
        return !IsValid(Pawn) || FVector::DistSquared(Pawn->GetActorLocation(), Destination.GetLocation()) < FMath::Square(150.f);
    }

    bool IsAlive(APawn* Pawn)
    {
        UAbilitySystemComponent* ASC = GetASC(Pawn);
        return IsValid(Pawn) && ASC && (!ASC->HasAttributeSetForAttribute(UYanHealthSet::GetHealthAttribute())
            || ASC->GetNumericAttribute(UYanHealthSet::GetHealthAttribute()) > 0.f);
    }

    void MovePawn(APawn* Pawn, const FTransform& Destination)
    {
        if (!IsValid(Pawn))
        {
            return;
        }
        if (UMoverComponent* Mover = Pawn->FindComponentByClass<UMoverComponent>())
        {
            TSharedPtr<FYanTeleportEffect> Effect = MakeShared<FYanTeleportEffect>();
            Effect->TargetLocation = Destination.GetLocation();
            Effect->TargetRotation = Destination.Rotator();
            Effect->bUseActorRotation = false;
            Effect->bOverrideVelocityAfterTeleport = true;
            Effect->VelocityAfterTeleport = FVector::ZeroVector;
            Mover->QueueInstantMovementEffect(Effect);
        }
        else
        {
            Pawn->TeleportTo(Destination.GetLocation(), Destination.Rotator());
        }
        if (APlayerController* Player = GetPlayer(Pawn))
        {
            UDomainExpansionClientComponent::GetOrCreate(Player)->ClientSetView(Destination.Rotator());
        }
    }

    void ApplyEffects(UAbilitySystemComponent* Source, UAbilitySystemComponent* Target,
        const TArray<TSubclassOf<UGameplayEffect>>& Effects, TArray<FActiveGameplayEffectHandle>& Handles)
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
            FGameplayEffectContextHandle Context = Source->MakeEffectContext();
            const FGameplayEffectSpecHandle Spec = Source->MakeOutgoingSpec(Effect, 1.f, Context);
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

    AActor* KeepReturnArea(UWorld* World, const FTransform& Transform)
    {
        AActor* Anchor = World->SpawnActor<ADomainEntryPoint>(Transform.GetLocation(), Transform.Rotator());
        if (Anchor)
        {
            UWorldPartitionStreamingSourceComponent* Source = NewObject<UWorldPartitionStreamingSourceComponent>(Anchor);
            Anchor->AddInstanceComponent(Source);
            Source->TargetState = EStreamingSourceTargetState::Activated;
            Source->RegisterComponent();
            Source->EnableStreamingSource();
        }
        return Anchor;
    }

    bool ReturnAreaReady(AActor* Anchor)
    {
        if (!IsValid(Anchor))
        {
            return false;
        }
        UWorldPartitionStreamingSourceComponent* Source = Anchor->FindComponentByClass<UWorldPartitionStreamingSourceComponent>();
        return Source && Source->IsStreamingCompleted();
    }
}

ADomainEntryPoint::ADomainEntryPoint()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

UDomainExpansionComponent::UDomainExpansionComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = 0.1f;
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
    const auto GetInterior = [this](AActor* Actor)
    {
        const int32 Id = GetSessionId(Actor);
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
    UAbilitySystemComponent* ASC = GetASC(Host);
    FGameplayAbilitySpec* Spec = ASC && Ability ? ASC->FindAbilitySpecFromClass(Ability) : nullptr;
    if (!Spec)
    {
        return false;
    }
    FGameplayEventData Event;
    Event.EventTag = TAG_DomainStart;
    Event.Instigator = Self;
    Event.Target = Target;
    return ASC->TriggerAbilityFromGameplayEvent(Spec->Handle, ASC->AbilityActorInfo.Get(), TAG_DomainStart, &Event, *ASC);
}

bool UDomainExpansionComponent::RegisterPreparation(APawn* Pawn, FGameplayTag HeroTag, TSubclassOf<UGameplayAbility> ExpansionAbility)
{
    UAbilitySystemComponent* ASC = GetASC(Pawn);
    if (bDestroyAfterReturn || !GetOwner()->HasAuthority() || !GetPlayer(Pawn) || !IsAlive(Pawn) || !ASC || !ASC->HasMatchingGameplayTag(HeroTag)
        || (HeroTag != TAG_PreGojo && HeroTag != TAG_PreSukuna) || !ExpansionAbility
        || IsPreparing(Pawn) || GetSessionId(Pawn) != 0 || Reserved.Contains(Pawn))
    {
        return false;
    }
    for (int32 Index = 0; Index < Preparations.Num(); ++Index)
    {
        const FDomainPreparation Other = Preparations[Index];
        UAbilitySystemComponent* OtherASC = GetASC(Other.Pawn);
        if (IsAlive(Other.Pawn) && Other.Pawn != Pawn && Other.HeroTag != HeroTag && OtherASC
            && OtherASC->HasMatchingGameplayTag(Other.HeroTag)
            && FVector::DistSquared(Pawn->GetActorLocation(), Other.Pawn->GetActorLocation()) <= FMath::Square(MatchDistance))
        {
            Preparations.RemoveAt(Index);
            Reserved.Add(Pawn);
            Reserved.Add(Other.Pawn);
            APawn* Gojo = HeroTag == TAG_PreGojo ? Pawn : Other.Pawn.Get();
            APawn* Sukuna = Gojo == Pawn ? Other.Pawn.Get() : Pawn;
            const bool bActivated = Trigger(GetOwner(), AdversarialAbility, Gojo, Sukuna);
            Reserved.Remove(Pawn);
            Reserved.Remove(Other.Pawn);
            return bActivated;
        }
    }
    FDomainPreparation& Preparation = Preparations.AddDefaulted_GetRef();
    Preparation.Pawn = Pawn;
    Preparation.HeroTag = HeroTag;
    Preparation.ExpansionAbility = ExpansionAbility;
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
    const FDomainPreparation Preparation = Preparations[Index];
    Preparations.RemoveAt(Index);
    if (bCancelled || !IsValid(Pawn) || GetSessionId(Pawn))
    {
        return;
    }
    APawn* Closest = nullptr;
    double BestDistance = FMath::Square(MatchDistance);
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        APawn* Candidate = It->Get() ? It->Get()->GetPawn() : nullptr;
        UModularTeamSubsystem* Teams = GetWorld()->GetSubsystem<UModularTeamSubsystem>();
        if (!Candidate || Candidate == Pawn || GetSessionId(Candidate) || Reserved.Contains(Candidate) || !IsAlive(Candidate)
            || (Teams && !Teams->CanCauseDamage(Pawn, Candidate)))
        {
            continue;
        }
        const double Distance = FVector::DistSquared(Pawn->GetActorLocation(), Candidate->GetActorLocation());
        if (Distance <= BestDistance)
        {
            BestDistance = Distance;
            Closest = Candidate;
        }
    }
    if (Closest)
    {
        Preparations.RemoveAll([Closest](const FDomainPreparation& Item) { return Item.Pawn == Closest; });
        Trigger(Pawn, Preparation.ExpansionAbility, Pawn, Closest);
    }
}

int32 UDomainExpansionComponent::BeginDomain(APawn* Self, APawn* Target, const FDomainExpansionSettings& Settings)
{
    UAbilitySystemComponent* SelfASC = GetASC(Self);
    UAbilitySystemComponent* TargetASC = GetASC(Target);
    if (bDestroyAfterReturn || !GetOwner()->HasAuthority() || !GetPlayer(Self) || !GetPlayer(Target) || Self == Target
        || GetSessionId(Self) || GetSessionId(Target) || !Settings.LevelDefinition
        || Settings.LevelDefinition->ExteriorLevel.IsNull() || !Settings.DomainAttribute.IsValid()
        || !Settings.InitializeDomainEffect || Settings.InitializeDomainEffect->GetDefaultObject<UGameplayEffect>()->DurationPolicy != EGameplayEffectDurationType::Instant
        || !SelfASC || !SelfASC->HasAttributeSetForAttribute(Settings.DomainAttribute)
        || (Settings.TargetLevelDefinition && (Settings.TargetLevelDefinition->ExteriorLevel.IsNull()
            || !TargetASC || !TargetASC->HasAttributeSetForAttribute(Settings.DomainAttribute))))
    {
        return 0;
    }
    FDomainExpansionSession Session;
    Session.Id = NextDomainSessionId++;
    Session.Self = Self;
    Session.Target = Target;
    Session.SelfASC = SelfASC;
    Session.TargetASC = TargetASC;
    Session.Settings = Settings;
    Session.SelfReturn = Self->GetActorTransform();
    Session.TargetReturn = Target->GetActorTransform();
    Session.SelfPlayer = GetPlayer(Self);
    Session.TargetPlayer = GetPlayer(Target);
    Session.Deadline = GetWorld()->GetTimeSeconds() + LoadTimeout;
    const auto Load = [this, &Session](int32 Slot, TSoftObjectPtr<UWorld> Map, const FTransform& Transform)
    {
        FDomainStreamedInstance& Instance = Session.Instances.AddDefaulted_GetRef();
        Instance.Slot = Slot;
        Instance.Map = Map;
        Instance.Transform = Transform;
        Instance.Name = FString::Printf(TEXT("Domain_%d_%d"), Session.Id, Slot);
        bool bSuccess = false;
        Instance.Level = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(this, Map, Transform, bSuccess, Instance.Name);
        return bSuccess && Instance.Level;
    };
    const FTransform SelfExteriorTransform = GetExteriorTransform(Self);
    const FTransform TargetExteriorTransform = GetExteriorTransform(Target);
    bool bLoaded = Load(0, Settings.LevelDefinition->ExteriorLevel, SelfExteriorTransform);
    if (bLoaded && Settings.TargetLevelDefinition)
    {
        bLoaded = Load(1, Settings.TargetLevelDefinition->ExteriorLevel,
            TargetExteriorTransform);
    }
    if (bLoaded && !Settings.LevelDefinition->InteriorLevel.IsNull())
    {
        const FVector Origin = InstanceOrigin + FVector(InstanceSpacing * (Session.Id - 1), 0, 0);
        bLoaded = Load(2, Settings.LevelDefinition->InteriorLevel, FTransform(Origin));
        Session.Level = Session.Instances.Last().Level;
    }
    if (!bLoaded)
    {
        for (FDomainStreamedInstance& Instance : Session.Instances)
        {
            if (Instance.Level)
            {
                Instance.Level->SetIsRequestingUnloadAndRemoval(true);
            }
        }
        return 0;
    }
    Session.SelfReturnSource = KeepReturnArea(GetWorld(), Session.SelfReturn);
    Session.TargetReturnSource = KeepReturnArea(GetWorld(), Session.TargetReturn);
    const int32 Id = Session.Id;
    Sessions.Add(MoveTemp(Session));
    InstallEffectGuards();
    UDomainExpansionClientComponent::GetOrCreate(GetPlayer(Self))->ClientTransitionLock(true);
    UDomainExpansionClientComponent::GetOrCreate(GetPlayer(Target))->ClientTransitionLock(true);
    UpdateViewers(Sessions.Last());
    UE_LOG(LogDomainExpansion, Log, TEXT("Session %d loading: %s / %s"), Id, *GetNameSafe(Self), *GetNameSafe(Target));
    return Id;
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
            if ((Instance.Slot == 2 && !bParticipant) || Instance.Viewers.Contains(Player))
            {
                continue;
            }
            Instance.Viewers.Add(Player);
            UDomainExpansionClientComponent::GetOrCreate(Player)->ClientLoad(Session.Id, Instance.Slot,
                Instance.Map, Instance.Transform, Instance.Name);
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
            Session->bSelfReturned |= bSuccess && Session->SelfPlayer == Player;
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
    if (Session.SelfASC.IsValid() && Session.SelfAttributeDelegate.IsValid())
    {
        Session.SelfASC->GetGameplayAttributeValueChangeDelegate(Session.Settings.DomainAttribute).Remove(Session.SelfAttributeDelegate);
        Session.SelfAttributeDelegate.Reset();
    }
    if (Session.TargetASC.IsValid() && Session.TargetAttributeDelegate.IsValid())
    {
        Session.TargetASC->GetGameplayAttributeValueChangeDelegate(Session.Settings.DomainAttribute).Remove(Session.TargetAttributeDelegate);
        Session.TargetAttributeDelegate.Reset();
    }
}

void UDomainExpansionComponent::ActivateSession(FDomainExpansionSession& Session)
{
    Session.bEntered = true;
    Session.Phase = EDomainSessionPhase::Active;
    TArray<FActiveGameplayEffectHandle> InitialEffects;
    const TArray<TSubclassOf<UGameplayEffect>> Initial = {Session.Settings.InitializeDomainEffect};
    ApplyEffects(Session.SelfASC.Get(), Session.SelfASC.Get(), Initial, InitialEffects);
    if (Session.Settings.TargetLevelDefinition)
    {
        ApplyEffects(Session.TargetASC.Get(), Session.TargetASC.Get(), Initial, InitialEffects);
    }
    const auto Bind = [this, Id = Session.Id](UAbilitySystemComponent* ASC, FGameplayAttribute Attribute)
    {
        return ASC->GetGameplayAttributeValueChangeDelegate(Attribute).AddWeakLambda(this,
            [this, Id](const FOnAttributeChangeData& Data)
        {
            if (Data.NewValue <= 0.f)
            {
                if (FDomainExpansionSession* Active = Sessions.FindByPredicate([Id](const FDomainExpansionSession& Item) { return Item.Id == Id; }))
                {
                    Active->bDomainDepleted = true;
                }
            }
        });
    };
    Session.SelfAttributeDelegate = Bind(Session.SelfASC.Get(), Session.Settings.DomainAttribute);
    if (Session.Settings.TargetLevelDefinition)
    {
        Session.TargetAttributeDelegate = Bind(Session.TargetASC.Get(), Session.Settings.DomainAttribute);
    }
    Session.bDomainDepleted = Session.SelfASC->GetNumericAttribute(Session.Settings.DomainAttribute) <= 0.f
        || (Session.Settings.TargetLevelDefinition && Session.TargetASC->GetNumericAttribute(Session.Settings.DomainAttribute) <= 0.f);
    UDomainExpansionClientComponent::GetOrCreate(GetPlayer(Session.Self))->ClientTransitionLock(false);
    UDomainExpansionClientComponent::GetOrCreate(GetPlayer(Session.Target))->ClientTransitionLock(false);
    ApplyEffects(Session.SelfASC.Get(), Session.SelfASC.Get(), Session.Settings.SelfGameplayEffect, Session.SelfEffects);
    ApplyEffects(Session.SelfASC.Get(), Session.TargetASC.Get(), Session.Settings.TargetGameplayEffect, Session.TargetEffects);
    UE_LOG(LogDomainExpansion, Log, TEXT("Session %d active"), Session.Id);
}

void UDomainExpansionComponent::StartReturn(FDomainExpansionSession& Session)
{
    if (Session.Phase == EDomainSessionPhase::Returning)
    {
        return;
    }
    RemoveAttributeListeners(Session);
    if (!Session.bNeedsReturn)
    {
        Session.SelfReturn = IsValid(Session.Self) ? Session.Self->GetActorTransform() : Session.SelfReturn;
        Session.TargetReturn = IsValid(Session.Target) ? Session.Target->GetActorTransform() : Session.TargetReturn;
    }
    Session.Phase = EDomainSessionPhase::Returning;
    Session.NextReturnAttempt = 0;
    Session.ReturnNotBefore = GetWorld()->GetTimeSeconds() + 1.f;
    UE_LOG(LogDomainExpansion, Log, TEXT("Session %d returning"), Session.Id);
    for (APawn* Pawn : {Session.Self.Get(), Session.Target.Get()})
    {
        if (APlayerController* Player = GetPlayer(Pawn))
        {
            UDomainExpansionClientComponent::GetOrCreate(Player)->ClientTransitionLock(true);
        }
    }
    if (Session.bNeedsReturn && ReturnAreaReady(Session.SelfReturnSource))
    {
        ReturnPawn(Session.Self, Session.SelfReturn);
    }
    if (Session.bNeedsReturn && ReturnAreaReady(Session.TargetReturnSource))
    {
        ReturnPawn(Session.Target, Session.TargetReturn);
    }
    RemoveEffects(Session.SelfASC.Get(), Session.SelfEffects);
    RemoveEffects(Session.TargetASC.Get(), Session.TargetEffects);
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
        Query.BindWeakLambda(this, [this, WeakASC = TWeakObjectPtr<UAbilitySystemComponent>(ASC)]
            (const FActiveGameplayEffectsContainer&, const FGameplayEffectSpec& Spec)
        {
            UAbilitySystemComponent* Source = Spec.GetContext().GetOriginalInstigatorAbilitySystemComponent();
            AActor* SourceActor = Source ? Source->GetAvatarActor() : Spec.GetContext().GetEffectCauser();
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
    Preparations.RemoveAll([](const FDomainPreparation& Item) { return !IsValid(Item.Pawn); });
    if (!Sessions.IsEmpty())
    {
        InstallEffectGuards();
    }
    const double Now = GetWorld()->GetTimeSeconds();
    TArray<int32> Finished;
    for (FDomainExpansionSession& Session : Sessions)
    {
        if ((!GetPlayer(Session.Self) || !GetPlayer(Session.Target) || !IsAlive(Session.Self) || !IsAlive(Session.Target))
            && Session.Phase != EDomainSessionPhase::Returning)
        {
            StartReturn(Session);
        }
        if (Session.Phase != EDomainSessionPhase::Returning)
        {
            UpdateViewers(Session);
        }
        if (Session.Phase == EDomainSessionPhase::Loading)
        {
            bool bReady = ReturnAreaReady(Session.SelfReturnSource) && ReturnAreaReady(Session.TargetReturnSource);
            for (const FDomainStreamedInstance& Instance : Session.Instances)
            {
                bReady &= Instance.Level->IsLevelVisible() && Instance.Ready.Contains(Session.SelfPlayer)
                    && Instance.Ready.Contains(Session.TargetPlayer);
            }
            if (Now > Session.Deadline)
            {
                StartReturn(Session);
            }
            else if (bReady)
            {
                const auto FindPoints = [](ULevelStreamingDynamic* Level, FTransform& SelfPoint, FTransform& TargetPoint)
                {
                    ADomainEntryPoint* Points[2] = {};
                    for (AActor* Actor : Level->GetLoadedLevel()->Actors)
                    {
                        if (ADomainEntryPoint* Point = Cast<ADomainEntryPoint>(Actor))
                        {
                            if (Point->ParticipantIndex >= 0 && Point->ParticipantIndex < 2)
                            {
                                if (Points[Point->ParticipantIndex])
                                {
                                    return false;
                                }
                                Points[Point->ParticipantIndex] = Point;
                            }
                        }
                    }
                    if (!Points[0] || !Points[1])
                    {
                        return false;
                    }
                    SelfPoint = Points[0]->GetActorTransform();
                    TargetPoint = Points[1]->GetActorTransform();
                    return true;
                };
                if (!Session.Level)
                {
                    ActivateSession(Session);
                }
                else if (!FindPoints(Session.Level, Session.SelfEntry, Session.TargetEntry)
                    || !FindPoints(Session.Instances[0].Level, Session.SelfReturn, Session.TargetReturn))
                {
                    StartReturn(Session);
                }
                else
                {
                    Session.SelfReturnSource->SetActorTransform(Session.SelfReturn);
                    Session.TargetReturnSource->SetActorTransform(Session.TargetReturn);
                    if (ReturnAreaReady(Session.SelfReturnSource) && ReturnAreaReady(Session.TargetReturnSource))
                    {
                        Session.bNeedsReturn = true;
                        Session.Phase = EDomainSessionPhase::Entering;
                        Session.Deadline = Now + 5.f;
                        MovePawn(Session.Self, Session.SelfEntry);
                        MovePawn(Session.Target, Session.TargetEntry);
                    }
                }
            }
        }
        else if (Session.Phase == EDomainSessionPhase::Entering)
        {
            if (AtDestination(Session.Self, Session.SelfEntry) && AtDestination(Session.Target, Session.TargetEntry))
            {
                ActivateSession(Session);
            }
            else if (Now > Session.Deadline)
            {
                StartReturn(Session);
            }
        }
        else if (Session.Phase == EDomainSessionPhase::Active && Session.bDomainDepleted)
        {
            StartReturn(Session);
        }
        if (Session.Phase == EDomainSessionPhase::Returning)
        {
            if (Now >= Session.ReturnNotBefore && (!Session.bNeedsReturn
                || (AtDestination(Session.Self, Session.SelfReturn) && AtDestination(Session.Target, Session.TargetReturn))))
            {
                if (!Session.bReturnConfirmationRequested)
                {
                    Session.bReturnConfirmationRequested = true;
                    for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
                    {
                        if (Player)
                        {
                            UDomainExpansionClientComponent::GetOrCreate(Player)->ClientUnload(Session.Id, Session.bNeedsReturn,
                                Player == Session.SelfPlayer ? Session.SelfReturn : Session.TargetReturn);
                        }
                    }
                }
                if ((Session.SelfPlayer.IsValid() && !Session.bSelfReturned) || (Session.TargetPlayer.IsValid() && !Session.bTargetReturned))
                {
                    continue;
                }
                if (Session.bEntered)
                {
                    TArray<FActiveGameplayEffectHandle> EndEffects;
                    ApplyEffects(Session.SelfASC.Get(), Session.SelfASC.Get(), Session.Settings.EndSelfGameplayEffect, EndEffects);
                    ApplyEffects(Session.SelfASC.Get(), Session.TargetASC.Get(), Session.Settings.EndTargetGameplayEffect, EndEffects);
                }
                for (APlayerController* Player : {Session.SelfPlayer.Get(), Session.TargetPlayer.Get()})
                {
                    if (Player)
                    {
                        UDomainExpansionClientComponent::GetOrCreate(Player)->ClientTransitionLock(false);
                    }
                }
                if (Session.SelfReturnSource)
                {
                    Session.SelfReturnSource->Destroy();
                }
                if (Session.TargetReturnSource)
                {
                    Session.TargetReturnSource->Destroy();
                }
                for (FDomainStreamedInstance& Instance : Session.Instances)
                {
                    for (const TWeakObjectPtr<APlayerController>& Viewer : Instance.Viewers)
                    {
                        if (Viewer.IsValid() && Viewer != Session.SelfPlayer && Viewer != Session.TargetPlayer)
                        {
                            UDomainExpansionClientComponent::GetOrCreate(Viewer.Get())->ClientUnload(Session.Id, false, FTransform::Identity);
                        }
                    }
                    Instance.Level->SetIsRequestingUnloadAndRemoval(true);
                }
                Finished.Add(Session.Id);
            }
            else if (Session.bNeedsReturn && Now >= Session.NextReturnAttempt)
            {
                // 返回失败时保留领域碰撞，不能把尚未离开的角色留在被卸载的场景中。
                Session.NextReturnAttempt = Now + 1.f;
                if (ReturnAreaReady(Session.SelfReturnSource) && !AtDestination(Session.Self, Session.SelfReturn))
                {
                    ReturnPawn(Session.Self, Session.SelfReturn);
                }
                if (ReturnAreaReady(Session.TargetReturnSource) && !AtDestination(Session.Target, Session.TargetReturn))
                {
                    ReturnPawn(Session.Target, Session.TargetReturn);
                }
            }
        }
    }
    for (int32 Id : Finished)
    {
        UE_LOG(LogDomainExpansion, Log, TEXT("Session %d finished"), Id);
        Sessions.RemoveAll([Id](const FDomainExpansionSession& Session) { return Session.Id == Id; });
        OnSessionFinished.Broadcast(Id);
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
            bDestroyAfterReturn = true;
            bPromoteChildrenOnDestroy = bPromoteChildren;
            Preparations.Reset();
            Reserved.Reset();
            // GameFeature 可在返回完成前重新激活，释放原组件名以免新实例回收此对象。
            Rename(*MakeUniqueObjectName(GetOwner(), GetClass(), TEXT("DomainReturning")).ToString(),
                nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
            for (FDomainExpansionSession& Session : Sessions)
            {
                StartReturn(Session);
            }
        }
        return;
    }
    Super::DestroyComponent(bPromoteChildren);
}

void UDomainExpansionComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    for (auto& Pair : EffectGuards)
    {
        if (UAbilitySystemComponent* ASC = Pair.Key.Get())
        {
            ASC->GameplayEffectApplicationQueries.RemoveAll([Handle = Pair.Value](const FGameplayEffectApplicationQuery& Query) { return Query.GetHandle() == Handle; });
        }
    }
    for (FDomainExpansionSession& Session : Sessions)
    {
        RemoveAttributeListeners(Session);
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
                UDomainExpansionClientComponent::GetOrCreate(Player)->ClientTransitionLock(false);
            }
        }
        for (FDomainStreamedInstance& Instance : Session.Instances)
        {
            for (const TWeakObjectPtr<APlayerController>& Viewer : Instance.Viewers)
            {
                if (Viewer.IsValid())
                {
                    UDomainExpansionClientComponent::GetOrCreate(Viewer.Get())->ClientUnload(Session.Id, false, FTransform::Identity);
                }
            }
            Instance.Level->SetIsRequestingUnloadAndRemoval(true);
        }
    }
    Super::EndPlay(Reason);
}

UDomainExpansionClientComponent::UDomainExpansionClientComponent()
{
    SetIsReplicatedByDefault(true);
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = 0.1f;
}

UDomainExpansionClientComponent* UDomainExpansionClientComponent::GetOrCreate(APlayerController* Player)
{
    UDomainExpansionClientComponent* Component = Player->FindComponentByClass<UDomainExpansionClientComponent>();
    if (!Component)
    {
        Component = NewObject<UDomainExpansionClientComponent>(Player);
        Player->AddInstanceComponent(Component);
        Component->RegisterComponent();
    }
    return Component;
}

void UDomainExpansionClientComponent::ClientLoad_Implementation(int32 SessionId, int32 Slot, const TSoftObjectPtr<UWorld>& Map,
    FTransform Transform, const FString& InstanceName)
{
    if (Instances.ContainsByPredicate([SessionId, Slot](const FDomainClientInstance& Item) { return Item.SessionId == SessionId && Item.Slot == Slot; }))
    {
        return;
    }
    FDomainClientInstance& Instance = Instances.AddDefaulted_GetRef();
    Instance.SessionId = SessionId;
    Instance.Slot = Slot;
    if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
    {
        Instance.OriginalPawn = Player->GetPawn();
    }
    // Listen Server 的本地玩家与服务器共用 World，不重复创建同名实例。
    if (GetOwner()->HasAuthority())
    {
        Instance.bReady = true;
        ServerReady(SessionId, Slot, true, false);
        return;
    }
    bool bSuccess = false;
    Instance.Level = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(this, Map, Transform, bSuccess, InstanceName);
    if (!bSuccess || !Instance.Level)
    {
        ServerReady(SessionId, Slot, false, false);
    }
}

void UDomainExpansionClientComponent::ClientUnload_Implementation(int32 SessionId, bool bWaitForReturn, FTransform ReturnTransform)
{
    for (FDomainClientInstance& Instance : Instances)
    {
        if (Instance.SessionId == SessionId && !Instance.bUnloading)
        {
            Instance.bUnloading = true;
            Instance.bWaitForReturn = bWaitForReturn;
            Instance.ReturnTransform = ReturnTransform;
            if (bWaitForReturn)
            {
                Instance.ReturnSource = KeepReturnArea(GetWorld(), ReturnTransform);
            }
        }
    }
}

void UDomainExpansionClientComponent::ClientSetView_Implementation(FRotator Rotation)
{
    if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
    {
        Player->SetControlRotation(Rotation);
    }
}

void UDomainExpansionClientComponent::ClientTransitionLock_Implementation(bool bLocked)
{
    if (bTransitionLocked != bLocked)
    {
        if (APlayerController* Player = Cast<APlayerController>(GetOwner()))
        {
            Player->SetIgnoreMoveInput(bLocked);
        }
        bTransitionLocked = bLocked;
    }
}

void UDomainExpansionClientComponent::ServerReady_Implementation(int32 SessionId, int32 Slot, bool bSuccess, bool bReturned)
{
    if (AGameStateBase* State = GetWorld()->GetGameState())
    {
        TInlineComponentArray<UDomainExpansionComponent*> Components(State);
        for (UDomainExpansionComponent* Manager : Components)
        {
            Manager->ClientReady(Cast<APlayerController>(GetOwner()), SessionId, Slot, bSuccess, bReturned);
        }
    }
}

void UDomainExpansionClientComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    TSet<int32> Returned;
    for (int32 Index = Instances.Num() - 1; Index >= 0; --Index)
    {
        FDomainClientInstance& Instance = Instances[Index];
        if (!Instance.bReady && !Instance.bUnloading && Instance.Level && Instance.Level->IsLevelVisible())
        {
            Instance.bReady = true;
            ServerReady(Instance.SessionId, Instance.Slot, true, false);
        }
        if (!Instance.bUnloading)
        {
            continue;
        }
        APlayerController* Player = Cast<APlayerController>(GetOwner());
        APawn* Pawn = Instance.OriginalPawn.Get();
        const bool bPawnReplaced = !Pawn || !Player || Player->GetPawn() != Pawn;
        if (!Instance.bWaitForReturn || bPawnReplaced || (ReturnAreaReady(Instance.ReturnSource) && AtDestination(Pawn, Instance.ReturnTransform)))
        {
            if (Instance.Level)
            {
                Instance.Level->SetIsRequestingUnloadAndRemoval(true);
            }
            if (Instance.ReturnSource)
            {
                Instance.ReturnSource->Destroy();
            }
            Returned.Add(Instance.SessionId);
            Instances.RemoveAt(Index);
        }
    }
    for (int32 Id : Returned)
    {
        if (!Instances.ContainsByPredicate([Id](const FDomainClientInstance& Item) { return Item.SessionId == Id; }))
        {
            ServerReady(Id, 0, true, true);
        }
    }
}

void UDomainExpansionClientComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    ClientTransitionLock_Implementation(false);
    for (FDomainClientInstance& Instance : Instances)
    {
        if (Instance.ReturnSource)
        {
            Instance.ReturnSource->Destroy();
        }
        if (Instance.Level)
        {
            Instance.Level->SetIsRequestingUnloadAndRemoval(true);
        }
    }
    Super::EndPlay(Reason);
}
