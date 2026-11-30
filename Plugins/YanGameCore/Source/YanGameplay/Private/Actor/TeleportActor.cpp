#include "Actor/TeleportActor.h"

#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "NiagaraComponent.h"
#include "WorldTrigger/WorldTriggerInputComponent.h"
#include "WorldTrigger/YanWorldTriggerRegistry.h"
#include "YanGameplayCueLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TeleportActor)

namespace
{
	constexpr float ExitHeightMargin = 100.f;
	constexpr int32 TeleporterEnteredWrap = 1000000;
}

ATeleportActor::ATeleportActor()
{
	ActivateCueTag = FGameplayTag::RequestGameplayTag(TEXT("GameplayCue.World.Teleporter.Activate"));
}

void ATeleportActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (UNiagaraComponent* Niagara = FindComponentByClass<UNiagaraComponent>())
	{
		Niagara->SetVariableFloat(TEXT("EdgeWidth"), TeleporterEdgeWidth);
		Niagara->SetVariableFloat(TEXT("PortalWidth"), TeleporterWidth);
		Niagara->SetVariableFloat(TEXT("PortalHeight"), TeleporterHeight);
		Niagara->SetVariableInt(TEXT("NumPlanes"), TeleporterNumPlanes);
		Niagara->SetVariableFloat(TEXT("Spread"), TeleporterSpread);
		Niagara->SetVariableFloat(TEXT("Phase"), TeleporterPhase);
		Niagara->SetVariableInt(TEXT("SystemEntered"), 0);
		Niagara->SetVariableFloat(TEXT("Brightness"), TeleporterBrightness);
		Niagara->SetVariableBool(TEXT("Inward"), bTeleporterInwardMotion);
	}

	if (bReceiverOnly)
	{
		if (UBoxComponent* Box = FindComponentByClass<UBoxComponent>())
		{
			Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}
}

void ATeleportActor::BeginPlay()
{
	Super::BeginPlay();
	UBoxComponent* Box = FindComponentByClass<UBoxComponent>();
	if (bReceiverOnly || !Box)
	{
		return;
	}

	RegisterToWorldTriggerSubsystem(Box);
	if (RegisteredTriggerId != 0)
	{
		BoundBox = Box;
		Box->OnComponentBeginOverlap.AddUniqueDynamic(this, &ThisClass::HandleBeginOverlap);
		if (UYanWorldTriggerSubsystem* Triggers = GetWorld()->GetSubsystem<UYanWorldTriggerSubsystem>())
		{
			Triggers->OnTeleportPresented.AddUniqueDynamic(this, &ThisClass::HandleTeleportPresented);
		}
	}
}

void ATeleportActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UBoxComponent* Box = BoundBox.Get())
	{
		Box->OnComponentBeginOverlap.RemoveDynamic(this, &ThisClass::HandleBeginOverlap);
	}
	BoundBox.Reset();

	if (RegisteredTriggerId != 0)
	{
		if (UYanWorldTriggerSubsystem* Triggers = GetWorld()->GetSubsystem<UYanWorldTriggerSubsystem>())
		{
			Triggers->OnTeleportPresented.RemoveDynamic(this, &ThisClass::HandleTeleportPresented);
		}
		UYanWorldTriggerSubsystem::UnregisterTrigger(this);
		RegisteredTriggerId = 0;
	}
	RegisteredDestinations.Reset();
	Super::EndPlay(EndPlayReason);
}

FVector ATeleportActor::GetExitLocation() const
{
	if (const UArrowComponent* ExitDirection = FindComponentByClass<UArrowComponent>())
	{
		return ExitDirection->GetComponentLocation() + ExitDirection->GetComponentQuat().RotateVector(ExitOffset);
	}
	return GetActorLocation() + GetActorQuat().RotateVector(ExitOffset);
}

FVector ATeleportActor::GetExitForward() const
{
	const UArrowComponent* ExitDirection = FindComponentByClass<UArrowComponent>();
	return ExitDirection ? ExitDirection->GetForwardVector() : GetActorForwardVector();
}

void ATeleportActor::NotifyTeleporterEntry(bool bEnter)
{
	TeleporterEntered = (TeleporterEntered + 1) % TeleporterEnteredWrap;
	if (UNiagaraComponent* Niagara = FindComponentByClass<UNiagaraComponent>())
	{
		Niagara->SetVariableInt(TEXT("SystemEntered"), TeleporterEntered);
		Niagara->SetVariableFloat(TEXT("UseDirection"), bEnter ? 1.f : -0.8f);
	}
}

void ATeleportActor::RegisterToWorldTriggerSubsystem(UBoxComponent* Box)
{
	RegisteredDestinations.Reset();
	FYanTeleporterRegistration Registration;
	Registration.bForceDirection = bForceDirection;
	Registration.PortalLocation = GetActorLocation();
	Registration.PortalNormal = GetActorForwardVector();
	Registration.MaxRelativeOffsetZ = FMath::Max(0.f, TeleporterHeight - ExitHeightMargin);
	Registration.bKeepRelativeEntryUponExit = bKeepRelativeEntryUponExit;
	Registration.bLaunchOnTeleport = bLaunchOnTeleport;
	Registration.LaunchMultiplier = LaunchMultiplier;

	for (ATeleportActor* Target : TeleportingTarget)
	{
		const int32 DestinationId = UYanWorldTriggerSubsystem::ComputeTriggerId(Target);
		if (DestinationId == 0 || RegisteredDestinations.Contains(DestinationId))
		{
			continue;
		}

		FYanTeleporterDestination& Destination = Registration.Destinations.AddDefaulted_GetRef();
		Destination.DestinationId = DestinationId;
		Destination.ExitLocation = Target->GetExitLocation();
		Destination.ExitForward = Target->GetExitForward();
		RegisteredDestinations.Emplace(DestinationId, Target);
	}

	RegisteredTriggerId = UYanWorldTriggerSubsystem::RegisterTeleporter(this, Box, Registration);
}

void ATeleportActor::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	APawn* OtherPawn = Cast<APawn>(OtherActor);
	if (!OtherPawn || !OtherPawn->IsLocallyControlled() || RegisteredTriggerId == 0)
	{
		return;
	}

	if (UWorldTriggerInputComponent* TriggerInput = UWorldTriggerInputComponent::FindOrAdd(OtherPawn))
	{
		TriggerInput->RequestTeleport(RegisteredTriggerId);
	}
}

void ATeleportActor::HandleTeleportPresented(APawn* Pawn, int32 TriggerId, int32 DestinationId)
{
	if (TriggerId != RegisteredTriggerId)
	{
		return;
	}

	const TWeakObjectPtr<ATeleportActor>* Destination = RegisteredDestinations.Find(DestinationId);
	if (!Destination)
	{
		return;
	}

	TeleporterDestination = Destination->Get();
	FGameplayCueParameters CueParams;
	CueParams.EffectCauser = this;
	CueParams.Instigator = Pawn;
	UYanGameplayCueLibrary::ExecuteGameplayCuePredicted(Pawn, ActivateCueTag, CueParams);
}
