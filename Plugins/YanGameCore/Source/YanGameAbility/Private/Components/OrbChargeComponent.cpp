#include "Components/OrbChargeComponent.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Sound/SoundBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OrbChargeComponent)

UOrbChargeComponent::UOrbChargeComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = false;
}

void UOrbChargeComponent::InitializeVisual(USceneComponent* InVisual, FVector2D InScaleRange, const TArray<TObjectPtr<USoundBase>>& InTierSounds)
{
	Visual = InVisual;
	ScaleRange = InScaleRange;
	TierSounds = InTierSounds;
	OnRep_ChargeAlpha();
}

void UOrbChargeComponent::AuthSetCharge(float Alpha, int32 Tier)
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}

	ChargeAlpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
	OnRep_ChargeAlpha();
	const uint8 NewTier = static_cast<uint8>(FMath::Clamp(Tier, 0, 255));
	if (NewTier != ChargeTier)
	{
		ChargeTier = NewTier;
		OnRep_ChargeTier();
	}
}

void UOrbChargeComponent::OnRep_ChargeAlpha()
{
	if (Visual)
	{
		Visual->SetRelativeScale3D(FVector(FMath::Lerp(ScaleRange.X, ScaleRange.Y, ChargeAlpha)));
	}
}

void UOrbChargeComponent::OnRep_ChargeTier()
{
	if (GetNetMode() == NM_DedicatedServer || TierSounds.IsEmpty())
	{
		return;
	}

	if (USoundBase* Sound = TierSounds[FMath::Min<int32>(ChargeTier, TierSounds.Num() - 1)])
	{
		UGameplayStatics::PlaySoundAtLocation(this, Sound, GetOwner()->GetActorLocation());
	}
}

void UOrbChargeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UOrbChargeComponent, ChargeAlpha);
	DOREPLIFETIME(UOrbChargeComponent, ChargeTier);
}
