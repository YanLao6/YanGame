#include "Actor/GojoChargeOrb.h"

#include "Components/OrbChargeComponent.h"
#include "Components/StaticMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GojoChargeOrb)

AGojoChargeOrb::AGojoChargeOrb()
{
	ChargeComponent = CreateDefaultSubobject<UOrbChargeComponent>(TEXT("ChargeComponent"));
	OrbMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("OrbMesh"));
	OrbMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	OrbMesh->SetCastShadow(false);
	RootComponent = OrbMesh;

	SetNetUpdateFrequency(60.0f);

	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
}

void AGojoChargeOrb::BeginPlay()
{
	Super::BeginPlay();

	ChargeComponent->InitializeVisual(OrbMesh, ScaleRange, TierSounds);
}

void AGojoChargeOrb::AuthSetCharge(float Alpha, int32 Tier)
{
	ChargeComponent->AuthSetCharge(Alpha, Tier);
}

float AGojoChargeOrb::GetChargeAlpha() const
{
	return ChargeComponent->GetChargeAlpha();
}

void AGojoChargeOrb::AuthFlyTo(const FVector& TargetLocation, USceneComponent* TargetComponent, FName TargetSocket)
{
	DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	FlyTargetLocation = TargetLocation;
	FlyTargetComponent = TargetComponent;
	FlyTargetSocket = TargetSocket;
	bFlying = true;
	SetActorTickEnabled(true);
}

FVector AGojoChargeOrb::GetFlyTarget() const
{
	const USceneComponent* TargetComponent = FlyTargetComponent.Get();
	return TargetComponent ? TargetComponent->GetSocketLocation(FlyTargetSocket) : FlyTargetLocation;
}

void AGojoChargeOrb::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// bFlying 只由服务器的 AuthFlyTo 置位
	if (!bFlying)
	{
		return;
	}

	const FVector Target = GetFlyTarget();
	const FVector NewLocation = FMath::VInterpConstantTo(GetActorLocation(), Target, DeltaSeconds, FlySpeed);
	SetActorLocation(NewLocation);

	if (!NewLocation.Equals(Target, 1.0f))
	{
		return;
	}

	bFlying = false;
	if (!OnArrived.ExecuteIfBound())
	{
		Destroy();
	}
}
