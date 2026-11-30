#include "OutOfBoundsVolume.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/HitResult.h"
#include "GameFramework/Pawn.h"
#include "ModularAbilityTags.h"
#include "Player/YanDeathAbility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutOfBoundsVolume)

AOutOfBoundsVolume::AOutOfBoundsVolume()
{
	TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("TriggerBox"));
	SetRootComponent(TriggerBox);
	TriggerBox->InitBoxExtent(FVector(5000.0, 5000.0, 200.0));
}

void AOutOfBoundsVolume::BeginPlay()
{
	Super::BeginPlay();
	TriggerBox->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	TriggerBox->SetGenerateOverlapEvents(true);
	TriggerBox->OnComponentBeginOverlap.AddUniqueDynamic(this, &ThisClass::HandleBeginOverlap);
}

void AOutOfBoundsVolume::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	TriggerBox->OnComponentBeginOverlap.RemoveDynamic(this, &ThisClass::HandleBeginOverlap);
	Super::EndPlay(EndPlayReason);
}

void AOutOfBoundsVolume::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (!HasAuthority())
	{
		return;
	}

	APawn* OtherPawn = Cast<APawn>(OtherActor);
	if (!OtherPawn)
	{
		return;
	}

	const UAbilitySystemComponent* TargetASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(OtherPawn);
	if (!TargetASC || TargetASC->HasMatchingGameplayTag(ModularAbilityTags::Status_Death_Dead))
	{
		return;
	}

	FGameplayEventData Payload;
	Payload.EventTag = GameplayEvent_Death;
	Payload.Instigator = this;
	Payload.Target = OtherPawn;
	UAbilitySystemBlueprintLibrary::SendGameplayEventToActor(OtherPawn, GameplayEvent_Death, Payload);
}
