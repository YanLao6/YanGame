#include "Actor/AttractorGojoBlue.h"

#include "Components/OrbChargeComponent.h"
#include "Components/StaticMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AttractorGojoBlue)

AAttractorGojoBlue::AAttractorGojoBlue()
{
	MeshComp = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MeshComp"));
	MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MeshComp->SetCastShadow(false);
	SetRootComponent(MeshComp);
	ChargeComponent = CreateDefaultSubobject<UOrbChargeComponent>(TEXT("ChargeComponent"));
	SetNetUpdateFrequency(60.0f);
}

void AAttractorGojoBlue::BeginPlay()
{
	Super::BeginPlay();
	ChargeComponent->InitializeVisual(MeshComp, ScaleRange, TierSounds);
	if (HasAuthority())
	{
		StartAttraction();
	}
}

float AAttractorGojoBlue::GetAttractRadius_Implementation() const
{
	return FMath::Lerp(AttractRadiusRange.X, AttractRadiusRange.Y, ChargeComponent->GetChargeAlpha());
}
