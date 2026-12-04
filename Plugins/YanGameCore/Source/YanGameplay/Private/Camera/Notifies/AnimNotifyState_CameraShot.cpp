#include "Camera/Notifies/AnimNotifyState_CameraShot.h"

#include "Camera/CameraStateComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "ContextualAnimSceneActorComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNotifyState_CameraShot)

void UAnimNotifyState_CameraShot::NotifyBegin(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, float TotalDuration, const FAnimNotifyEventReference& EventReference)
{
	Super::NotifyBegin(MeshComp, Animation, TotalDuration, EventReference);

	CleanupStaleEntries();

	if (!IsValid(MeshComp) || !ShotTag.IsValid())
	{
		return;
	}

	AActor* OwnerActor = MeshComp->GetOwner();
	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(OwnerActor);
	if (!CameraState)
	{
		return;
	}

	// 若同一 Mesh 上已有未回收记录（如蒙太奇重入），先回收旧句柄
	if (FActiveNotifyCameraState* Existing = ActiveStatesByMesh.Find(MeshComp))
	{
		if (UCameraStateComponent* ExistingState = Existing->CameraState.Get())
		{
			if (Existing->ActionID.IsValid())
			{
				ExistingState->StopCameraAction(Existing->ActionID);
			}
			if (Existing->ShotHandle.IsValid())
			{
				ExistingState->PopCameraShot(Existing->ShotHandle);
			}
		}
		ActiveStatesByMesh.Remove(MeshComp);
	}

	AActor* FocusTarget = bAutoResolveContextualTarget ? ResolveContextualTarget(OwnerActor) : nullptr;

	FCameraShotRequest Request;
	Request.ShotTag = ShotTag;
	Request.LayerOverride = LayerOverride;
	Request.bOverrideLayer = bOverrideLayer;
	Request.PriorityOverride = PriorityOverride;
	Request.FocusTarget = FocusTarget;
	Request.ScalarParam = ScalarParam;
	Request.bLocalOnly = bLocalOnly;
	Request.SourceObject = this;

	FActiveNotifyCameraState State;
	State.CameraState = CameraState;
	State.ShotHandle = CameraState->PushCameraShot(Request);

	if (OptionalActionTag.IsValid())
	{
		State.ActionID = CameraState->PlayCameraActionByTag(OptionalActionTag, FocusTarget);
	}

	if (State.ShotHandle.IsValid() || State.ActionID.IsValid())
	{
		ActiveStatesByMesh.Add(MeshComp, State);
	}
}

void UAnimNotifyState_CameraShot::NotifyEnd(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference)
{
	if (MeshComp)
	{
		FActiveNotifyCameraState ActiveState;
		if (ActiveStatesByMesh.RemoveAndCopyValue(MeshComp, ActiveState))
		{
			if (UCameraStateComponent* CameraState = ActiveState.CameraState.Get())
			{
				if (ActiveState.ActionID.IsValid())
				{
					CameraState->StopCameraAction(ActiveState.ActionID);
				}
				if (ActiveState.ShotHandle.IsValid())
				{
					CameraState->PopCameraShot(ActiveState.ShotHandle);
				}
			}
		}
	}

	CleanupStaleEntries();
	Super::NotifyEnd(MeshComp, Animation, EventReference);
}

FString UAnimNotifyState_CameraShot::GetNotifyName_Implementation() const
{
	if (ShotTag.IsValid())
	{
		return FString::Printf(TEXT("CameraShot: %s"), *ShotTag.ToString());
	}
	return TEXT("CameraShot");
}

AActor* UAnimNotifyState_CameraShot::ResolveContextualTarget(const AActor* OwnerActor) const
{
	if (!IsValid(OwnerActor))
	{
		return nullptr;
	}

	const UContextualAnimSceneActorComponent* CASComponent = OwnerActor->FindComponentByClass<UContextualAnimSceneActorComponent>();
	if (!CASComponent)
	{
		return nullptr;
	}

	const FContextualAnimSceneBindings& Bindings = CASComponent->GetBindings();
	if (ContextualTargetRole != NAME_None)
	{
		if (const FContextualAnimSceneBinding* RoleBinding = Bindings.FindBindingByRole(ContextualTargetRole))
		{
			AActor* RoleActor = RoleBinding->GetActor();
			if (IsValid(RoleActor) && RoleActor != OwnerActor)
			{
				return RoleActor;
			}
		}
	}

	for (const FContextualAnimSceneBinding& Binding : Bindings.GetBindings())
	{
		AActor* BoundActor = Binding.GetActor();
		if (IsValid(BoundActor) && BoundActor != OwnerActor)
		{
			return BoundActor;
		}
	}

	return nullptr;
}

void UAnimNotifyState_CameraShot::CleanupStaleEntries()
{
	for (auto It = ActiveStatesByMesh.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			if (UCameraStateComponent* CameraState = It.Value().CameraState.Get())
			{
				if (It.Value().ActionID.IsValid())
				{
					CameraState->StopCameraAction(It.Value().ActionID);
				}
				if (It.Value().ShotHandle.IsValid())
				{
					CameraState->PopCameraShot(It.Value().ShotHandle);
				}
			}
			It.RemoveCurrent();
		}
	}
}
