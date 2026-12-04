#include "Camera/Tasks/AbilityTask_SetCameraParameters.h"

#include "Camera/CameraStateComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbilityTask_SetCameraParameters)

UAbilityTask_SetCameraParameters* UAbilityTask_SetCameraParameters::SetCameraParameterPreset(
	UGameplayAbility* OwningAbility,
	FGameplayTag PresetTag,
	bool bStopImmediatelyOnEnd)
{
	UAbilityTask_SetCameraParameters* Task = NewAbilityTask<UAbilityTask_SetCameraParameters>(OwningAbility);
	Task->RequestedPresetTag = PresetTag;
	Task->bStopImmediately = bStopImmediatelyOnEnd;
	return Task;
}

UAbilityTask_SetCameraParameters* UAbilityTask_SetCameraParameters::SetCameraParameters(
	UGameplayAbility* OwningAbility,
	const TArray<FCameraParameterOverrideEntry>& Overrides,
	bool bStopImmediatelyOnEnd)
{
	UAbilityTask_SetCameraParameters* Task = NewAbilityTask<UAbilityTask_SetCameraParameters>(OwningAbility);
	Task->RequestedOverrides = Overrides;
	Task->bStopImmediately = bStopImmediatelyOnEnd;
	return Task;
}

void UAbilityTask_SetCameraParameters::Activate()
{
	Super::Activate();

	AActor* AvatarActor = GetAvatarActor();
	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(AvatarActor);
	if (!CameraState)
	{
		UE_LOGF(LogYanCamera, Warning, "AbilityTask_SetCameraParameters 激活失败：Avatar [%ls] 缺少 UCameraStateComponent",
			*GetNameSafe(AvatarActor));
		EndTask();
		return;
	}

	BoundCameraState = CameraState;

	if (RequestedPresetTag.IsValid())
	{
		ActiveOverrideHandle = CameraState->PushParameterOverridePreset(RequestedPresetTag);
	}
	else if (!RequestedOverrides.IsEmpty())
	{
		ActiveOverrideHandle = CameraState->PushParameterOverrides(RequestedOverrides);
	}

	if (!ActiveOverrideHandle.IsValid())
	{
		EndTask();
		return;
	}

	if (ShouldBroadcastAbilityTaskDelegates())
	{
		OnParametersApplied.Broadcast();
	}
}

void UAbilityTask_SetCameraParameters::OnDestroy(bool bInOwnerFinished)
{
	const bool bWasActive = ActiveOverrideHandle.IsValid();

	if (UCameraStateComponent* CameraState = BoundCameraState.Get())
	{
		if (ActiveOverrideHandle.IsValid())
		{
			CameraState->PopParameterOverride(ActiveOverrideHandle, bStopImmediately);
		}
	}

	ActiveOverrideHandle.Reset();
	BoundCameraState.Reset();

	if (bWasActive && ShouldBroadcastAbilityTaskDelegates())
	{
		OnParametersCleared.Broadcast();
	}

	Super::OnDestroy(bInOwnerFinished);
}
