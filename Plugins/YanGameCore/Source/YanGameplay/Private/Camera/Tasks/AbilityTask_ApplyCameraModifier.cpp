#include "Camera/Tasks/AbilityTask_ApplyCameraModifier.h"

#include "Camera/CameraStateComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbilityTask_ApplyCameraModifier)

UAbilityTask_ApplyCameraModifier* UAbilityTask_ApplyCameraModifier::ApplyCameraModifier(
	UGameplayAbility* OwningAbility,
	FGameplayTag ModifierTag,
	float ScalarParam,
	int32 PriorityOverride,
	bool bLocalOnly)
{
	UAbilityTask_ApplyCameraModifier* Task = NewAbilityTask<UAbilityTask_ApplyCameraModifier>(OwningAbility);
	Task->RequestedModifierTag = ModifierTag;
	Task->RequestedScalarParam = ScalarParam;
	Task->RequestedPriorityOverride = PriorityOverride;
	Task->bRequestedLocalOnly = bLocalOnly;
	return Task;
}

void UAbilityTask_ApplyCameraModifier::Activate()
{
	Super::Activate();

	AActor* AvatarActor = GetAvatarActor();
	UCameraStateComponent* CameraState = UCameraStateComponent::FindCameraStateComponent(AvatarActor);
	if (!CameraState || !RequestedModifierTag.IsValid())
	{
		UE_LOGF(LogYanCamera, Warning, "AbilityTask_ApplyCameraModifier 激活失败：Avatar [%ls] 缺少组件或标签 [%ls] 无效",
			*GetNameSafe(AvatarActor), *RequestedModifierTag.ToString());
		EndTask();
		return;
	}

	BoundCameraState = CameraState;

	FCameraShotRequest Request;
	Request.ShotTag = RequestedModifierTag;
	Request.LayerOverride = ECameraShotLayer::Global;
	Request.bOverrideLayer = true;
	Request.PriorityOverride = RequestedPriorityOverride;
	Request.ScalarParam = RequestedScalarParam;
	Request.bLocalOnly = bRequestedLocalOnly;
	Request.SourceObject = Ability;

	ActiveModifierHandle = CameraState->PushCameraShot(Request);
	if (!ActiveModifierHandle.IsValid())
	{
		EndTask();
		return;
	}

	if (ShouldBroadcastAbilityTaskDelegates())
	{
		OnModifierApplied.Broadcast();
	}
}

void UAbilityTask_ApplyCameraModifier::OnDestroy(bool bInOwnerFinished)
{
	const bool bWasActive = ActiveModifierHandle.IsValid();

	if (UCameraStateComponent* CameraState = BoundCameraState.Get())
	{
		if (ActiveModifierHandle.IsValid())
		{
			CameraState->PopCameraShot(ActiveModifierHandle);
		}
	}

	ActiveModifierHandle.Reset();
	BoundCameraState.Reset();

	if (bWasActive && ShouldBroadcastAbilityTaskDelegates())
	{
		OnModifierRemoved.Broadcast();
	}

	Super::OnDestroy(bInOwnerFinished);
}
