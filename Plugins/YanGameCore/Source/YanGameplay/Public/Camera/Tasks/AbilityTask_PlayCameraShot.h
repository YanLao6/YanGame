#pragma once

#include "CoreMinimal.h"
#include "Abilities/Tasks/AbilityTask.h"
#include "Camera/GameplayCameraTypes.h"
#include "Services/CameraActionInstanceID.h"
#include "AbilityTask_PlayCameraShot.generated.h"

#define UE_API YANGAMEPLAY_API

class AActor;
class UCameraStateComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FCameraShotAbilityTaskDelegate);

/**
 * 技能运镜任务：在技能激活期间压入一条可复制运镜请求，并可选启动一条镜头动作。
 *
 * 技能正常结束、被取消或 Avatar 销毁时在 OnDestroy 自动回收句柄，避免运镜残留。
 */
UCLASS(MinimalAPI)
class UAbilityTask_PlayCameraShot : public UAbilityTask
{
	GENERATED_BODY()

public:
	/** 运镜句柄成功压入时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FCameraShotAbilityTaskDelegate OnShotStarted;

	/** 运镜句柄回收结束时触发。 */
	UPROPERTY(BlueprintAssignable, Category = "Yan|Camera")
	FCameraShotAbilityTaskDelegate OnShotEnded;

	/**
	 * 在技能生命周期内播放指定标签的运镜（以及可选镜头动作）。
	 *
	 * @param OwningAbility      所属技能。
	 * @param ShotTag            运镜目录标签（Camera.Shot.*）。
	 * @param FocusTarget        可选聚焦目标 Actor（处决对象、锁敌目标或击杀者）。
	 * @param PriorityOverride   优先级覆写，小于 0 时沿用目录默认优先级。
	 * @param ScalarParam        可选自定义浮点参数，写入 ShotScalarParam 变量。
	 * @param OptionalActionTag  可选附加镜头动作标签（如 Camera.Action.AimAtTarget）。
	 * @param bLocalOnly         是否仅在本地压入而不通过 FastArray 复制。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Tasks", meta = (HidePin = "OwningAbility", DefaultToSelf = "OwningAbility", BlueprintInternalUseOnly = "TRUE"))
	static UE_API UAbilityTask_PlayCameraShot* PlayCameraShot(
		UGameplayAbility* OwningAbility,
		FGameplayTag ShotTag,
		AActor* FocusTarget = nullptr,
		int32 PriorityOverride = -1,
		float ScalarParam = 0.0f,
		FGameplayTag OptionalActionTag = FGameplayTag(),
		bool bLocalOnly = false);

	//~Begin UGameplayTask Interface
	UE_API virtual void Activate() override;
	UE_API virtual void OnDestroy(bool bInOwnerFinished) override;
	//~End UGameplayTask Interface

private:
	FGameplayTag RequestedShotTag;
	TWeakObjectPtr<AActor> RequestedFocusTarget;
	int32 RequestedPriorityOverride = -1;
	float RequestedScalarParam = 0.0f;
	FGameplayTag RequestedActionTag;
	bool bRequestedLocalOnly = false;

	TWeakObjectPtr<UCameraStateComponent> BoundCameraState;
	FCameraShotHandle ActiveShotHandle;
	FCameraActionInstanceID ActiveActionID;
};

#undef UE_API
