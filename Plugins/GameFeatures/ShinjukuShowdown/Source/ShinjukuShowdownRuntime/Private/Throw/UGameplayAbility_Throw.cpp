#include "Throw/UGameplayAbility_Throw.h"

#include "ContextualAnimSceneActorComponent.h"
#include "ContextualAnimUtilities.h"
#include "GameFramework/Pawn.h"
#include "NativeGameplayTags.h"
#include "TargetingSystem/TargetingPreset.h"
#include "TargetingSystem/TargetingSubsystem.h"
#include "Throw/ThrowTargetingSelection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UGameplayAbility_Throw)
#include UE_INLINE_GENERATED_CPP_BY_NAME(ThrowTargetingSelection)

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_Ability_ShinjukuShowdown_Throw, "Ability.ShinjukuShowdown.Throw");

UGameplayAbility_Throw::UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InstancingPolicy   = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;
	ActivationPolicy   = EModularAbilityActivationPolicy::OnInputTriggered;
	SetAssetTags(FGameplayTagContainer(TAG_Ability_ShinjukuShowdown_Throw));

	TargetingPreset = CreateDefaultSubobject<UTargetingPreset>(TEXT("ThrowTargetingPreset"));
	TargetingPreset->GetMutableTargetingTaskSet().Tasks.Add(CreateDefaultSubobject<UThrowTargetingSelection>(TEXT("ThrowTargetingSelection")));
}

void UGameplayAbility_Throw::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	const uint32 RequestSerial = ++TargetingRequestSerial;
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	APawn* Primary = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	if (!IsValid(Primary) || !Primary->HasAuthority() || !IsValid(SceneAsset) || !IsValid(TargetingPreset))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, false, true);
		return;
	}

	UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Primary);
	if (!Targeting)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, false, true);
		return;
	}

	FTargetingSourceContext SourceContext;
	SourceContext.SourceActor                                                  = Primary;
	const FTargetingRequestHandle RequestHandle                                = UTargetingSubsystem::MakeTargetRequestHandle(TargetingPreset, SourceContext);
	FTargetingImmediateTaskData::FindOrAdd(RequestHandle).bReleaseOnCompletion = true;
	Targeting->ExecuteTargetingRequestWithHandle(RequestHandle, FTargetingRequestDelegate::CreateUObject(this, &ThisClass::OnTargetingCompleted, RequestSerial));
}

void UGameplayAbility_Throw::OnTargetingCompleted(const FTargetingRequestHandle RequestHandle, const uint32 RequestSerial)
{
	if (!IsActive() || TargetingRequestSerial != RequestSerial)
	{
		return;
	}

	const FGameplayAbilityActorInfo* ActorInfo     = GetCurrentActorInfo();
	APawn*                           Primary       = ActorInfo ? Cast<APawn>(ActorInfo->AvatarActor.Get()) : nullptr;
	const FTargetingSourceContext*   SourceContext = FTargetingSourceContext::Find(RequestHandle);
	bool                             bStarted      = false;
	if (IsValid(Primary) && SourceContext && SourceContext->SourceActor == Primary)
	{
		if (const UTargetingSubsystem* Targeting = UTargetingSubsystem::GetTargetingSubsystem(Primary))
		{
			TArray<AActor*> Candidates;
			Targeting->GetTargetingResultsActors(RequestHandle, Candidates);
			bStarted = TryStartThrow(*Primary, Candidates);
		}
	}

	if (IsActive() && TargetingRequestSerial == RequestSerial)
	{
		EndAbility(GetCurrentAbilitySpecHandle(), ActorInfo, GetCurrentActivationInfo(), false, !bStarted);
	}
}

bool UGameplayAbility_Throw::TryStartThrow(APawn& Primary, const TArray<AActor*>& Candidates) const
{
	UContextualAnimSceneActorComponent* PrimaryComponent = Primary.FindComponentByClass<UContextualAnimSceneActorComponent>();
	if (!IsValid(SceneAsset) || !IsValid(PrimaryComponent) || PrimaryComponent->IsInActiveScene())
	{
		return false;
	}

	const FVector    Origin                 = Primary.GetActorLocation();
	const FVector    Forward                = Primary.GetActorForwardVector();
	constexpr double RangeSquared           = FMath::Square(static_cast<double>(UThrowTargetingSelection::RangeCm));
	double           NearestDistanceSquared = RangeSquared;
	APawn*           Secondary              = nullptr;
	for (AActor* Candidate : Candidates)
	{
		APawn* Player = Cast<APawn>(Candidate);
		if (!IsValid(Player) || Player == &Primary || !Player->IsPlayerControlled())
		{
			continue;
		}

		const FVector Delta           = Player->GetActorLocation() - Origin;
		const double  DistanceSquared = Delta.SizeSquared();
		if (FVector::DotProduct(Forward, Delta) <= 0.0 || DistanceSquared > RangeSquared ||
		    (Secondary && DistanceSquared >= NearestDistanceSquared))
		{
			continue;
		}

		if (const UContextualAnimSceneActorComponent* SecondaryComponent = Player->FindComponentByClass<UContextualAnimSceneActorComponent>();
			!IsValid(SecondaryComponent) || SecondaryComponent->IsInActiveScene())
		{
			continue;
		}

		Secondary              = Player;
		NearestDistanceSquared = DistanceSquared;
	}

	if (!Secondary)
	{
		return false;
	}

	FContextualAnimSceneBindings Bindings;
	return UContextualAnimUtilities::BP_CreateContextualAnimSceneBindingsForTwoActors(SceneAsset, FContextualAnimSceneBindingContext(&Primary), FContextualAnimSceneBindingContext(Secondary), Bindings) && PrimaryComponent->StartContextualAnimScene(Bindings);
}
