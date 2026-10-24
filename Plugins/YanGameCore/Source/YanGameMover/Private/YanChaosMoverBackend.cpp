#include "YanChaosMoverBackend.h"

#include "YanChaosMoverSimulation.h"
#include "YanMoverComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanChaosMoverBackend)

UYanChaosMoverBackendComponent::UYanChaosMoverBackendComponent()
{
	SimulationClass = UYanChaosMoverSimulation::StaticClass();
}

void UYanChaosMoverBackendComponent::InitSimulation()
{
	if (UYanMoverComponent* Mover = Cast<UYanMoverComponent>(&GetMoverComponent()))
	{
		if (!Mover->PrepareMovementConfiguration())
		{
			return;
		}
	}
	Super::InitSimulation();
}
