#include "Actor/DamageZoneActor.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Components/BoxComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DamageZoneActor)

DEFINE_LOG_CATEGORY_STATIC(LogDamageZone, Log, All);

ADamageZoneActor::ADamageZoneActor()
{
	TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("TriggerBox"));
	SetRootComponent(TriggerBox);
	TriggerBox->InitBoxExtent(FVector(100.0));
}

void ADamageZoneActor::BeginPlay()
{
	Super::BeginPlay();
	TriggerBox->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	TriggerBox->SetGenerateOverlapEvents(true);
	TriggerBox->OnComponentBeginOverlap.AddUniqueDynamic(this, &ThisClass::HandleBeginOverlap);
}

void ADamageZoneActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	TriggerBox->OnComponentBeginOverlap.RemoveDynamic(this, &ThisClass::HandleBeginOverlap);
	Super::EndPlay(EndPlayReason);
}

void ADamageZoneActor::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (!OtherActor || OtherActor == this)
	{
		return;
	}

	UAbilitySystemComponent* TargetASC = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(OtherActor);
	if (!TargetASC)
	{
		return;
	}

	if (!DamageEffect)
	{
		UE_LOG(LogDamageZone, Log, TEXT("%s: 未配置 DamageEffect，未施加任何效果。"), *GetName());
		return;
	}

	FGameplayEffectContextHandle Context = TargetASC->MakeEffectContext();
	Context.AddInstigator(this, this);
	const FGameplayEffectSpecHandle Spec = TargetASC->MakeOutgoingSpec(DamageEffect, EffectLevel, Context);
	if (!Spec.IsValid())
	{
		return;
	}

	if (DamageSetByCallerTag.IsValid())
	{
		Spec.Data->SetSetByCallerMagnitude(DamageSetByCallerTag, DamageMagnitude);
	}
	TargetASC->ApplyGameplayEffectSpecToSelf(*Spec.Data.Get());
}
