#pragma once

#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Domain/DomainEntryPoint.h"
#include "Domain/DomainExteriorActor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

namespace DomainExpansionInternal
{
	inline constexpr float IdleCoordinatorTickInterval = 0.1f;

	inline bool AtDestination(APawn* Pawn, const FTransform& Destination)
	{
		return !IsValid(Pawn) || FVector::DistSquared(Pawn->GetActorLocation(), Destination.GetLocation()) < FMath::Square(150.0f);
	}

	inline AActor* KeepReturnArea(UWorld* World, const FTransform& Transform)
	{
		if (!World)
		{
			return nullptr;
		}
		AActor* Anchor = World->SpawnActor<ADomainEntryPoint>(Transform.GetLocation(), Transform.Rotator());
		if (Anchor)
		{
			UWorldPartitionStreamingSourceComponent* Source = NewObject<UWorldPartitionStreamingSourceComponent>(Anchor);
			Anchor->AddInstanceComponent(Source);
			Source->TargetState = EStreamingSourceTargetState::Activated;
			Source->RegisterComponent();
			Source->EnableStreamingSource();
		}
		return Anchor;
	}

	inline bool ReturnAreaReady(AActor* Anchor)
	{
		if (!IsValid(Anchor))
		{
			return false;
		}
		UWorldPartitionStreamingSourceComponent* Source = Anchor->FindComponentByClass<UWorldPartitionStreamingSourceComponent>();
		return Source && Source->IsStreamingCompleted();
	}

	inline void ApplyExteriorPhaseToLevel(ULevelStreamingDynamic* LevelStreaming, EDomainExteriorPhase Phase, float CrackAlpha)
	{
		if (!LevelStreaming)
		{
			return;
		}
		ULevel* LoadedLevel = LevelStreaming->GetLoadedLevel();
		if (!LoadedLevel)
		{
			return;
		}
		for (AActor* Actor : LoadedLevel->Actors)
		{
			if (ADomainExteriorActor* ExteriorActor = Cast<ADomainExteriorActor>(Actor))
			{
				ExteriorActor->ApplyPhaseState(Phase, CrackAlpha);
			}
		}
	}
}
