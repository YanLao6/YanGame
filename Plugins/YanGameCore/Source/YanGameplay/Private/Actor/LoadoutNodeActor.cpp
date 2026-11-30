#include "Actor/LoadoutNodeActor.h"

#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Player/YanLoadoutComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LoadoutNodeActor)

ALoadoutNodeActor::ALoadoutNodeActor()
{
	PrimaryActorTick.bCanEverTick = true;
	TriggerVolume = CreateDefaultSubobject<USphereComponent>(TEXT("TriggerVolume"));
	TriggerVolume->InitSphereRadius(400.f);
	SetRootComponent(TriggerVolume);
	NodeVisual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("NodeVisual"));
	NodeVisual->SetupAttachment(TriggerVolume);
}

void ALoadoutNodeActor::BeginPlay()
{
	Super::BeginPlay();
	TriggerVolume->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	TriggerVolume->SetGenerateOverlapEvents(true);
	NodeVisual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void ALoadoutNodeActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!HasAuthority())
	{
		return;
	}

	const AGameStateBase* GameState = GetWorld()->GetGameState();
	if (!GameState)
	{
		return;
	}

	TArray<AActor*> Occupants;
	TriggerVolume->GetOverlappingActors(Occupants, APawn::StaticClass());

	TArray<TPair<UYanLoadoutComponent*, bool>, TInlineAllocator<8>> ActivePlayers;
	int32 ActiveOccupants = 0;
	for (const APlayerState* PlayerState : GameState->PlayerArray)
	{
		if (!PlayerState)
		{
			continue;
		}

		UYanLoadoutComponent* Loadout = PlayerState->FindComponentByClass<UYanLoadoutComponent>();
		if (!Loadout || Loadout->IsFullyUnlocked())
		{
			continue;
		}

		const APawn* Pawn = PlayerState->GetPawn();
		const bool bInside = Pawn && Occupants.Contains(Pawn);
		ActiveOccupants += bInside ? 1 : 0;
		ActivePlayers.Emplace(Loadout, bInside);
	}

	const bool bContested = ActiveOccupants >= 2;
	for (const auto& [Loadout, bInside] : ActivePlayers)
	{
		if (IsValid(Loadout))
		{
			AdvanceCapture(*Loadout, bInside, bContested, DeltaSeconds);
		}
	}
}

void ALoadoutNodeActor::AdvanceCapture(UYanLoadoutComponent& Loadout, bool bInside, bool bContested, float DeltaSeconds) const
{
	float Progress = Loadout.GetCaptureProgress();
	if (bInside)
	{
		if (bContested)
		{
			return;
		}
		Progress += DeltaSeconds / CaptureDuration;
	}
	else if (DecayDuration > 0.f)
	{
		Progress -= DeltaSeconds / DecayDuration;
	}
	else
	{
		Progress = 0.f;
	}

	if (Progress >= 1.f)
	{
		Loadout.GrantSelectionSlot();
		Progress = 0.f;
	}
	Loadout.SetCaptureProgress(FMath::Clamp(Progress, 0.f, 1.f));
}
