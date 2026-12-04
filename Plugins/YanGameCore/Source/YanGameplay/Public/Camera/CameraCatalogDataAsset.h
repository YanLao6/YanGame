#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "Engine/DataAsset.h"
#include "CameraCatalogDataAsset.generated.h"

#define UE_API YANGAMEPLAY_API

class UCameraAction;
class UCameraShakeAsset;
class UCameraVariableCollection;

/**
 * 全局或玩法模式的镜头资产注册表。
 *
 * 维护 GameplayTag 到 CameraRig、CameraShake、CameraAction 模板与参数覆写预设的映射，
 * 以及 Mover 运动模式到 Global 修饰器 Tag 的自动绑定，让运镜迭代全部数据驱动。
 */
UCLASS(MinimalAPI, BlueprintType)
class UCameraCatalogDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 按运镜或修饰器标签查找对应的配置条目。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API bool FindShotConfig(FGameplayTag ShotTag, FCameraShotConfig& OutConfig) const;

	/** 按震屏标签查找 CameraShake 资产。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API const UCameraShakeAsset* FindShakeAsset(FGameplayTag ShakeTag) const;

	/** 按动作标签查找 CameraAction 模板实例。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API const UCameraAction* FindActionTemplate(FGameplayTag ActionTag) const;

	/** 按 Mover 运动模式名查找对应的 Global 修饰器标签。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API FGameplayTag FindMoverModifierTag(FName MovementModeName) const;

	/** 按标签查找平滑参数覆写预设列表。 */
	UE_API const TArray<FCameraParameterOverrideEntry>* FindParameterSetterPreset(FGameplayTag PresetTag) const;

	/** 返回共享相机变量集合资产。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UCameraVariableCollection* GetVariableCollection() const { return VariableCollection; }

	/** 返回玩法状态到相机变量的绑定表。 */
	const FCameraVariableBindingTable& GetVariableBindings() const { return VariableBindings; }

	/** 收集所有主层运镜引用的 CameraRig 资产，供导演构建阶段登记依赖。 */
	UE_API void GatherReferencedCameraRigs(TArray<UCameraRigAsset*>& OutRigs) const;

public:
	/** 运镜与修饰器标签到 Rig / 层级 / 优先级 / 强制视角策略的映射。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	TMap<FGameplayTag, FCameraShotConfig> ShotConfigs;

	/** 震屏标签到 UCameraShakeAsset 的映射。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	TMap<FGameplayTag, TObjectPtr<UCameraShakeAsset>> ShakeAssets;

	/** 镜头动作标签到内联 UCameraAction 模板的映射（如 UAimAtActorCameraAction）。 */
	UPROPERTY(EditDefaultsOnly, Instanced, BlueprintReadOnly, Category = "Yan|Camera")
	TMap<FGameplayTag, TObjectPtr<UCameraAction>> ActionTemplates;

	/** Mover 运动模式名称（如 Sliding / WallGrinding / Grappling）到修饰器标签的映射。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	TMap<FName, FGameplayTag> MoverModeModifierTags;

	/** 参数覆写预设表，供瞬态冲击或技能任务按标签应用平滑参数覆写。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	TMap<FGameplayTag, FCameraShotConfig> ParameterSetterPresets;

	/** 关联的共享相机变量集合（如 CV_HeroCameraVars）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	TObjectPtr<UCameraVariableCollection> VariableCollection;

	/** 玩法状态到具体相机变量资产的绑定表。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|Camera")
	FCameraVariableBindingTable VariableBindings;
};

#undef UE_API
