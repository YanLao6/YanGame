#include "Actor/GojoAttractOrb.h"

#include "Kismet/GameplayStatics.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GojoAttractOrb)

DEFINE_LOG_CATEGORY_STATIC(LogGojoAttractOrb, Log, All);

AGojoAttractOrb::AGojoAttractOrb()
{
	ScaleRange = FVector2D(0.2f, 0.8f);
	InnerRadius = 100.0f;
	PullSpeed = 1000.0f;
	AttractionRefreshInterval = 0.016f;
	MoveSpeed = 1000.0f;
	PushSpeed = 1000.0f;
	AimDistanceRange = FVector2D(100.0f, 50000.0f);
}

void AGojoAttractOrb::BeginPlay()
{
	Super::BeginPlay();

	if (HasAuthority())
	{
		StartAttraction();
	}

	if (GetNetMode() != NM_DedicatedServer)
	{
		LoadedDetonateEffect = DetonateEffect.LoadSynchronous();
		LoadedDetonateSound = DetonateSound.LoadSynchronous();
	}
}

void AGojoAttractOrb::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopAttraction();

	Super::EndPlay(EndPlayReason);
}

void AGojoAttractOrb::AuthDetonate(const FVector& Location)
{
	if (!HasAuthority())
	{
		UE_LOGF(LogGojoAttractOrb, Warning, "AuthDetonate called without authority on %ls", *GetName());
		return;
	}

	UE_LOGF(LogGojoAttractOrb, Log, "Detonating GojoAttractOrb %ls at (%.1f, %.1f, %.1f)", *GetName(), Location.X, Location.Y, Location.Z);
	MulticastDetonate(Location);
	Destroy();
}

void AGojoAttractOrb::MulticastDetonate_Implementation(FVector_NetQuantize Location)
{
	// 专用服务器上 BeginPlay 不加载资源，两个指针均为空
	if (LoadedDetonateEffect)
	{
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, LoadedDetonateEffect, Location);
	}

	if (LoadedDetonateSound)
	{
		UGameplayStatics::PlaySoundAtLocation(this, LoadedDetonateSound, Location);
	}
}

float AGojoAttractOrb::GetAttractRadius_Implementation() const
{
	return FMath::Lerp(AttractRadiusRange.X, AttractRadiusRange.Y, GetChargeAlpha());
}
