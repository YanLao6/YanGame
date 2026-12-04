#include "Camera/Notifies/AnimNotify_CameraShake.h"

#include "Camera/CameraStateComponent.h"
#include "Components/SkeletalMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNotify_CameraShake)

void UAnimNotify_CameraShake::Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference)
{
	Super::Notify(MeshComp, Animation, EventReference);

	if (!IsValid(MeshComp) || !ShakeTag.IsValid() || Scale <= 0.0f)
	{
		return;
	}

	if (UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(MeshComp->GetOwner()))
	{
		CameraState->PlayCameraShakeByTag(ShakeTag, Scale, PlaySpace);
	}
}

FString UAnimNotify_CameraShake::GetNotifyName_Implementation() const
{
	if (ShakeTag.IsValid())
	{
		return FString::Printf(TEXT("CameraShake: %s"), *ShakeTag.ToString());
	}
	return TEXT("CameraShake");
}
