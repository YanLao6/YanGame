#include "Hero/HeroCameraMode.h"

#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Hero/HeroPawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HeroCameraMode)

void UHeroCameraMode::UpdateView(float DeltaTime)
{
	const AHeroPawn* Hero = Cast<AHeroPawn>(GetTargetActor());
	if (!Hero)
	{
		return;
	}

	View.Location = Hero->IsFirstPersonView()
		? Hero->FirstPersonMesh->GetSocketLocation(TEXT("FPCamera"))
		: Hero->CameraBoom->GetSocketLocation(USpringArmComponent::SocketName);
	View.Rotation = Hero->GetControlRotation();
	View.ControlRotation = View.Rotation;
	View.FieldOfView = FMath::Lerp(FieldOfView, Hero->ADSFieldOfView, Hero->GetADSAlpha());
}
