#pragma once

#include "CoreMinimal.h"
#include "Abilities/Tasks/AbilityTask.h"
#include "Camera/GameplayCameraTypes.h"
#include "AbilityTask_SetCameraParameters.generated.h"

#define UE_API YANGAMEPLAY_API

class UCameraStateComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FCameraParametersAbilityTaskDelegate);

/**
 * 技能相机参数覆写任务：在技能生命周期内平滑覆写相机变量（支持目录预设或自定义覆写列表）。
 *
 * 技能结束或取消时自动触发 BlendOut 或立即停止覆写，避免参数残留。
 */
UCLASS(MinimalAPI)
class UAbilityTask_SetCameraParameters : public UAbilityTask
{
	GENERATED_BODY()

public:
	/** 参数覆写成功启动时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FCameraParametersAbilityTaskDelegate OnParametersApplied;

	/** 参数覆写回收停止时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FCameraParametersAbilityTaskDelegate OnParametersCleared;

	/** 按镜头目录中的参数预设标签应用平滑覆写。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Tasks", meta = (HidePin = "OwningAbility", DefaultToSelf = "OwningAbility", BlueprintInternalUseOnly = "TRUE"))
	static UE_API UAbilityTask_SetCameraParameters* SetCameraParameterPreset(
		UGameplayAbility* OwningAbility,
		FGameplayTag PresetTag,
		bool bStopImmediatelyOnEnd = false);

	/** 应用自定义参数覆写数组。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Tasks", meta = (HidePin = "OwningAbility", DefaultToSelf = "OwningAbility", BlueprintInternalUseOnly = "TRUE"))
	static UE_API UAbilityTask_SetCameraParameters* SetCameraParameters(
		UGameplayAbility* OwningAbility,
		const TArray<FCameraParameterOverrideEntry>& Overrides,
		bool bStopImmediatelyOnEnd = false);

	//~Begin UGameplayTask Interface
	UE_API virtual void Activate() override;
	UE_API virtual void OnDestroy(bool bInOwnerFinished) override;
	//~End UGameplayTask Interface

private:
	FGameplayTag RequestedPresetTag;
	TArray<FCameraParameterOverrideEntry> RequestedOverrides;
	bool bStopImmediately = false;

	TWeakObjectPtr<UCameraStateComponent> BoundCameraState;
	FCameraShotHandle ActiveOverrideHandle;
};

#undef UE_API
