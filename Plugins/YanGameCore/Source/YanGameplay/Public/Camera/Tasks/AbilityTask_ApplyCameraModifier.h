#pragma once

#include "CoreMinimal.h"
#include "Abilities/Tasks/AbilityTask.h"
#include "Camera/GameplayCameraTypes.h"
#include "AbilityTask_ApplyCameraModifier.generated.h"

#define UE_API YANGAMEPLAY_API

class UCameraStateComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FCameraModifierAbilityTaskDelegate);

/**
 * 技能镜头修饰器任务：在技能激活期间压入一条 Global 层修饰器 Rig（与 1P/3P 基础镜头正交叠加）。
 *
 * 技能结束、取消或 Avatar 失效时自动回收修饰器，避免状态泄露。
 */
UCLASS(MinimalAPI)
class UAbilityTask_ApplyCameraModifier : public UAbilityTask
{
	GENERATED_BODY()

public:
	/** 修饰器压入成功时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FCameraModifierAbilityTaskDelegate OnModifierApplied;

	/** 修饰器回收移除时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FCameraModifierAbilityTaskDelegate OnModifierRemoved;

	/**
	 * 在技能生命周期内叠加指定标签的 Global 镜头修饰器。
	 *
	 * @param OwningAbility     所属技能。
	 * @param ModifierTag       修饰器目录标签（Camera.Modifier.*）。
	 * @param ScalarParam       可选标量参数。
	 * @param PriorityOverride  优先级覆写，小于 0 时沿用目录默认优先级。
	 * @param bLocalOnly        是否仅在本地压入而不通过 FastArray 复制。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Tasks", meta = (HidePin = "OwningAbility", DefaultToSelf = "OwningAbility", BlueprintInternalUseOnly = "TRUE"))
	static UE_API UAbilityTask_ApplyCameraModifier* ApplyCameraModifier(
		UGameplayAbility* OwningAbility,
		FGameplayTag ModifierTag,
		float ScalarParam = 0.0f,
		int32 PriorityOverride = -1,
		bool bLocalOnly = false);

	//~Begin UGameplayTask Interface
	UE_API virtual void Activate() override;
	UE_API virtual void OnDestroy(bool bInOwnerFinished) override;
	//~End UGameplayTask Interface

private:
	FGameplayTag RequestedModifierTag;
	float RequestedScalarParam = 0.0f;
	int32 RequestedPriorityOverride = -1;
	bool bRequestedLocalOnly = false;

	TWeakObjectPtr<UCameraStateComponent> BoundCameraState;
	FCameraShotHandle ActiveModifierHandle;
};

#undef UE_API
