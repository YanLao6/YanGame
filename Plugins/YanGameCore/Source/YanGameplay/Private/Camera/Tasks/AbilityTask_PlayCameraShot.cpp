#include "Camera/Tasks/AbilityTask_PlayCameraShot.h"

#include "Camera/CameraStateComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbilityTask_PlayCameraShot)

UAbilityTask_PlayCameraShot* UAbilityTask_PlayCameraShot::PlayCameraShot(
	UGameplayAbility* OwningAbility,
	FGameplayTag ShotTag,
	AActor* FocusTarget,
	int32 PriorityOverride,
	float ScalarParam,
	FGameplayTag OptionalActionTag,
	bool bLocalOnly)
{
	UAbilityTask_PlayCameraShot* Task = NewAbilityTask<UAbilityTask_PlayCameraShot>(OwningAbility);
	Task->RequestedShotTag = ShotTag;
	Task->RequestedFocusTarget = FocusTarget;
	Task->RequestedPriorityOverride = PriorityOverride;
	Task->RequestedScalarParam = ScalarParam;
	Task->RequestedActionTag = OptionalActionTag;
	Task->bRequestedLocalOnly = bLocalOnly;
	return Task;
}

void UAbilityTask_PlayCameraShot::Activate()
{
	Super::Activate();

	AActor* AvatarActor = GetAvatarActor();
	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(AvatarActor);
	if (!CameraState)
	{
		UE_LOGF(LogYanCamera, Warning, "AbilityTask_PlayCameraShot 激活失败：Avatar [%ls] 缺少 UCameraStateComponent",
			*GetNameSafe(AvatarActor));
		EndTask();
		return;
	}

	BoundCameraState = CameraState;

	if (RequestedShotTag.IsValid())
	{
		FCameraShotRequest Request;
		Request.ShotTag = RequestedShotTag;
		Request.FocusTarget = RequestedFocusTarget.Get();
		Request.PriorityOverride = RequestedPriorityOverride;
		Request.ScalarParam = RequestedScalarParam;
		Request.bLocalOnly = bRequestedLocalOnly;
		Request.SourceObject = Ability;
		ActiveShotHandle = CameraState->PushCameraShot(Request);
	}

	if (RequestedActionTag.IsValid())
	{
		ActiveActionID = CameraState->PlayCameraActionByTag(RequestedActionTag, RequestedFocusTarget.Get());
	}

	if (!ActiveShotHandle.IsValid() && !ActiveActionID.IsValid())
	{
		EndTask();
		return;
	}

	if (ShouldBroadcastAbilityTaskDelegates())
	{
		OnShotStarted.Broadcast();
	}
}

void UAbilityTask_PlayCameraShot::OnDestroy(bool bInOwnerFinished)
{
	const bool bHadActiveEffect = ActiveShotHandle.IsValid() || ActiveActionID.IsValid();

	if (UCameraStateComponent* CameraState = BoundCameraState.Get())
	{
		if (ActiveActionID.IsValid())
		{
			CameraState->StopCameraAction(ActiveActionID);
		}
		if (ActiveShotHandle.IsValid())
		{
			CameraState->PopCameraShot(ActiveShotHandle);
		}
	}

	ActiveActionID = FCameraActionInstanceID();
	ActiveShotHandle.Reset();
	BoundCameraState.Reset();

	if (bHadActiveEffect && ShouldBroadcastAbilityTaskDelegates())
	{
		OnShotEnded.Broadcast();
	}

	Super::OnDestroy(bInOwnerFinished);
}
