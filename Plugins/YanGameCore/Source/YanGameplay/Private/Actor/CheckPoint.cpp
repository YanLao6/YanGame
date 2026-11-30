#include "Actor/CheckPoint.h"

#include "Components/BoxComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CheckPoint)

void ACheckPoint::BeginPlay()
{
	Super::BeginPlay();
	if (Box)
	{
		BoundBox = Box.Get();
		Box->OnComponentBeginOverlap.AddDynamic(this, &ThisClass::OnBoxBeginOverlap);
	}
}

void ACheckPoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UBoxComponent* Component = BoundBox.Get())
	{
		Component->OnComponentBeginOverlap.RemoveDynamic(this, &ThisClass::OnBoxBeginOverlap);
	}
	BoundBox.Reset();
	Super::EndPlay(EndPlayReason);
}

void ACheckPoint::OnBoxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
}
