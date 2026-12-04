#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"
#include "GameplayCueNotify_Static.h"
#include "GameplayTagContainer.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "CameraCueLibrary.generated.h"

#define UE_API YANGAMEPLAY_API

class AActor;

/**
 * 瞬态镜头冲击与反馈函数库。
 *
 * 统一以 AGameplayCameraManager::IsPawnLocallyViewedByAnyPlayer 过滤，
 * 确保玩家本人及正在观战该玩家的客户端同享一致的震屏与短时参数/修饰器冲击，其他客户端零开销。
 */
UCLASS(MinimalAPI)
class UCameraCueLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * 若目标角色正被任意本地玩家观看（玩家自己或观战端），播放震屏与可选瞬态修饰器/参数预设。
	 *
	 * @param TargetActor                  受冲击的目标 Actor（角色或其归属对象）。
	 * @param ShakeTag                     震屏目录标签（Camera.Shake.*）。
	 * @param Scale                        震屏振幅倍率。
	 * @param OptionalTransientModifierTag 可选瞬态参数预设或 Global 修饰器标签。
	 * @param Duration                     瞬态修饰器持续时间（秒），到时自动回收。
	 * @param PlaySpace                    震屏应用空间。
	 * @return 是否在本地成功触发了至少一项反馈。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Cue")
	static UE_API bool PlayCameraImpulseForViewedTarget(
		AActor* TargetActor,
		FGameplayTag ShakeTag,
		float Scale = 1.0f,
		FGameplayTag OptionalTransientModifierTag = FGameplayTag(),
		float Duration = 0.0f,
		ECameraShakePlaySpace PlaySpace = ECameraShakePlaySpace::CameraLocal);
};

/**
 * 瞬态镜头冲击 GameplayCueNotify 资产基类。
 *
 * 策划可创建派生蓝图并填写默认震屏标签、瞬态参数预设与持续时间，供开火后坐力、受击顿帧、爆炸与闪现直接触发。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayCueNotify_CameraImpulse : public UGameplayCueNotify_Static
{
	GENERATED_BODY()

public:
	/** 默认触发的震屏标签；若留空则尝试从 GameplayCueParameters.AggregatedSourceTags 中解析 Camera.Shake.* 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera", meta = (Categories = "Camera.Shake"))
	FGameplayTag DefaultShakeTag;

	/** 默认震屏倍率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float DefaultScale = 1.0f;

	/** 是否用 GameplayCueParameters.RawMagnitude（大于 0 时）乘算默认倍率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	bool bUseCueMagnitudeAsScale = true;

	/** 默认震屏空间。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	ECameraShakePlaySpace DefaultPlaySpace = ECameraShakePlaySpace::CameraLocal;

	/** 可选叠加的瞬态参数预设或 Global 修饰器标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera", meta = (Categories = "Camera.Modifier,Camera.Shot"))
	FGameplayTag OptionalTransientModifierTag;

	/** 瞬态参数预设或修饰器自动回收时间（秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float TransientDuration = 0.2f;

	//~Begin UGameplayCueNotify_Static Interface
	UE_API virtual bool OnExecute_Implementation(AActor* MyTarget, const FGameplayCueParameters& Parameters) const override;
	//~End UGameplayCueNotify_Static Interface
};

#undef UE_API
