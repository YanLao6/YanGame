#include "Components/YanTechniqueComponent.h"

#include "Abilities/AS_RestoreBurnout.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemGlobals.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanTechniqueComponent)

UYanTechniqueComponent::UYanTechniqueComponent()
{
	SetIsReplicatedByDefault(true);
}

UYanTechniqueComponent* UYanTechniqueComponent::Get(const AActor* Actor)
{
	return Actor ? Actor->FindComponentByClass<UYanTechniqueComponent>() : nullptr;
}

void UYanTechniqueComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, BurntTechniques);
}

void UYanTechniqueComponent::EndPlay(EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PendingBurnoutTimer);
	}
	PendingBurnoutTags.Reset();
	Super::EndPlay(EndPlayReason);
}

UAbilitySystemComponent* UYanTechniqueComponent::GetAbilitySystem()
{
	if (!CachedAbilitySystem.IsValid())
	{
		CachedAbilitySystem = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner());
	}
	return CachedAbilitySystem.Get();
}

void UYanTechniqueComponent::CollectAvailableTechniques(TArray<FGameplayAbilitySpecHandle>& OutHandles, TArray<FText>& OutNames)
{
	UAbilitySystemComponent* ASC = GetAbilitySystem();
	if (!ASC)
	{
		return;
	}

	TArray<FGameplayAbilitySpecHandle> AllHandles;
	ASC->GetAllAbilities(AllHandles);
	for (const FGameplayAbilitySpecHandle Handle : AllHandles)
	{
		const FGameplayAbilitySpec* Spec = ASC->FindAbilitySpecFromHandle(Handle);
		const UYanTechniqueAbility* Technique = Spec ? Cast<UYanTechniqueAbility>(Spec->Ability) : nullptr;
		if (Technique && !IsRestoreAbility(*Technique))
		{
			OutHandles.Add(Handle);
			OutNames.Add(Technique->DisplayName);
		}
	}
}

void UYanTechniqueComponent::CollectRestorableTechniques(TArray<FGameplayTag>& OutTechniqueTags, TArray<FText>& OutNames) const
{
	for (const FYanBurntTechnique& Record : BurntTechniques)
	{
		if (!Record.TechniqueTag.MatchesTag(RestoreAbilityTag))
		{
			const UYanTechniqueAbility* Technique = Cast<UYanTechniqueAbility>(Record.Ability.GetDefaultObject());
			OutTechniqueTags.Add(Record.TechniqueTag);
			OutNames.Add(Technique ? Technique->DisplayName : FText());
		}
	}
}

bool UYanTechniqueComponent::HasRestoreOpportunity() const
{
	const UAbilitySystemComponent* ASC = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(GetOwner());
	return ASC && FindRestoreOpportunity(*ASC).IsValid();
}

void UYanTechniqueComponent::ScheduleBurnout(FGameplayTagContainer BurnoutTags)
{
	AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !Owner->HasAuthority() || !World || BurnoutTags.IsEmpty())
	{
		return;
	}

	PendingBurnoutTags.AppendTags(BurnoutTags);
	if (!PendingBurnoutTimer.IsValid())
	{
		PendingBurnoutTimer = World->GetTimerManager().SetTimerForNextTick(this, &ThisClass::ExecutePendingBurnout);
	}
}

void UYanTechniqueComponent::ExecutePendingBurnout()
{
	PendingBurnoutTimer.Invalidate();
	FGameplayTagContainer BurnoutTags = MoveTemp(PendingBurnoutTags);
	PendingBurnoutTags.Reset();

	UAbilitySystemComponent* ASC = GetAbilitySystem();
	if (!ASC || !GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}

	TArray<FGameplayAbilitySpecHandle> AllHandles;
	ASC->GetAllAbilities(AllHandles);
	bool bAnyBurnt = false;
	for (const FGameplayAbilitySpecHandle Handle : AllHandles)
	{
		const FGameplayAbilitySpec* Spec = ASC->FindAbilitySpecFromHandle(Handle);
		const UYanTechniqueAbility* Technique = Spec ? Cast<UYanTechniqueAbility>(Spec->Ability) : nullptr;
		if (Technique && !IsRestoreAbility(*Technique) && Technique->TechniqueTag.MatchesAny(BurnoutTags))
		{
			bAnyBurnt |= BurnoutSpec(*ASC, *Spec);
		}
	}

	if (bAnyBurnt)
	{
		GrantRestoreOpportunity();
	}
}

void UYanTechniqueComponent::ServerCommitRestore_Implementation(FGameplayTag TechniqueTag)
{
	if (bCommittingRestore || !TechniqueTag.IsValid() || TechniqueTag.MatchesTag(RestoreAbilityTag))
	{
		return;
	}

	UAbilitySystemComponent* ASC = GetAbilitySystem();
	if (!ASC || !GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}
	const FGameplayAbilitySpecHandle RestoreHandle = FindRestoreOpportunity(*ASC);
	if (!RestoreHandle.IsValid())
	{
		return;
	}

	TGuardValue<bool> CommittingRestore(bCommittingRestore, true);
	const int32 BurntIndex = BurntTechniques.IndexOfByPredicate([TechniqueTag](const FYanBurntTechnique& Record)
	{
		return Record.TechniqueTag.MatchesTagExact(TechniqueTag);
	});
	if (!RestoreFromRecord(BurntIndex))
	{
		return;
	}

	GrantRestoreOpportunityToOpponents();
	if (const FGameplayAbilitySpec* RestoreSpec = ASC->FindAbilitySpecFromHandle(RestoreHandle))
	{
		BurnoutSpec(*ASC, *RestoreSpec);
	}
}

void UYanTechniqueComponent::GrantRestoreOpportunity()
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !RestoreAbilityTag.IsValid() || HasRestoreOpportunity())
	{
		return;
	}

	const int32 BurntIndex = BurntTechniques.IndexOfByPredicate([this](const FYanBurntTechnique& Record)
	{
		return Record.TechniqueTag.MatchesTag(RestoreAbilityTag);
	});
	RestoreFromRecord(BurntIndex);
}

bool UYanTechniqueComponent::IsRestoreAbility(const UYanTechniqueAbility& Ability) const
{
	return Ability.IsA<UAS_RestoreBurnout>() || Ability.TechniqueTag.MatchesTag(RestoreAbilityTag);
}

FGameplayAbilitySpecHandle UYanTechniqueComponent::FindRestoreOpportunity(const UAbilitySystemComponent& ASC) const
{
	if (RestoreAbilityTag.IsValid())
	{
		TArray<FGameplayAbilitySpecHandle> AllHandles;
		ASC.GetAllAbilities(AllHandles);
		for (const FGameplayAbilitySpecHandle Handle : AllHandles)
		{
			const FGameplayAbilitySpec* Spec = ASC.FindAbilitySpecFromHandle(Handle);
			const UYanTechniqueAbility* Technique = Spec ? Cast<UYanTechniqueAbility>(Spec->Ability) : nullptr;
			if (Technique && !Spec->PendingRemove && IsRestoreAbility(*Technique))
			{
				return Handle;
			}
		}
	}
	return FGameplayAbilitySpecHandle();
}

bool UYanTechniqueComponent::BurnoutSpec(UAbilitySystemComponent& ASC, const FGameplayAbilitySpec& Spec)
{
	const UYanTechniqueAbility* Technique = Cast<UYanTechniqueAbility>(Spec.Ability);
	if (!Technique || Spec.PendingRemove)
	{
		return false;
	}

	FYanBurntTechnique& Record = BurntTechniques.AddDefaulted_GetRef();
	Record.Ability = Technique->GetClass();
	Record.TechniqueTag = IsRestoreAbility(*Technique) ? RestoreAbilityTag : Technique->TechniqueTag;
	Record.Level = Spec.Level;
	Record.InputTags = Spec.GetDynamicSpecSourceTags();
	ASC.ClearAbility(Spec.Handle);
	return true;
}

bool UYanTechniqueComponent::RestoreFromRecord(int32 BurntIndex)
{
	UAbilitySystemComponent* ASC = GetAbilitySystem();
	if (!ASC || !BurntTechniques.IsValidIndex(BurntIndex) || !BurntTechniques[BurntIndex].Ability)
	{
		return false;
	}

	FYanBurntTechnique Record = MoveTemp(BurntTechniques[BurntIndex]);
	BurntTechniques.RemoveAt(BurntIndex);
	FGameplayAbilitySpec NewSpec(Record.Ability, Record.Level);
	NewSpec.GetDynamicSpecSourceTags().AppendTags(Record.InputTags);
	if (ASC->GiveAbility(NewSpec).IsValid())
	{
		return true;
	}

	BurntTechniques.Insert(MoveTemp(Record), FMath::Min(BurntIndex, BurntTechniques.Num()));
	return false;
}

void UYanTechniqueComponent::GrantRestoreOpportunityToOpponents()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		if (*It != GetOwner())
		{
			if (UYanTechniqueComponent* Opponent = Get(*It))
			{
				Opponent->GrantRestoreOpportunity();
			}
		}
	}
}
