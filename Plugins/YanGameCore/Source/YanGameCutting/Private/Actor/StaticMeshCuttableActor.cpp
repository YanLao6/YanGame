#include "Actor/StaticMeshCuttableActor.h"

#include "Components/StaticMeshComponent.h"
#include "GeometryCollection/GeometryCollectionComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StaticMeshCuttableActor)

AStaticMeshCuttableActor::AStaticMeshCuttableActor()
{
	CutMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CutMesh"));
	CutMesh->SetupAttachment(GeoCollectionComp);
}

void AStaticMeshCuttableActor::BeginPlay()
{
	if (IsValid(CutMesh))
	{
		InitializeFromStaticMesh(CutMesh->GetStaticMesh());
		CutMesh->SetHiddenInGame(false);
	}

	Super::BeginPlay();
}
