#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "CameraAssetAuthoringLibrary.generated.h"

#define UE_API YANGAMEPLAY_API

class UCameraAsset;
class UCameraCatalogDataAsset;
class UCameraRigAsset;
class UCameraShakeAsset;
class UCameraVariableCollection;
class UDoubleCameraVariable;

/**
 * 编辑器期 GameplayCameras 资产装配函数库。
 *
 * 为自动化脚本与编辑器批处理提供通用且零硬编码路径的镜头资产装配入口：
 * 构建变量集合、1P/3P/观战/修饰器/运镜 CameraRig、CameraShake 与 CameraAsset，并执行原生 Build 编译。
 */
UCLASS(MinimalAPI)
class UCameraAssetAuthoringLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 在变量集合资产中创建/复用全部标准双精度与布尔玩法变量，并返回完整绑定表。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API FCameraVariableBindingTable PopulateDefaultVariableCollection(UCameraVariableCollection* VariableCollection);

	/** 配置并编译第一人称基础 Rig（眼位节点 + 旋转解析 + FirstPerson 参数 + 镜头节点 + 平滑过渡）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureFirstPersonRig(UCameraRigAsset*                   CameraRig,
	                                           const FCameraVariableBindingTable& VariableBindings,
	                                           FName                              HeadSocketName   = TEXT("FPCamera"),
	                                           FVector                            EyeOffset        = FVector::ZeroVector,
	                                           float                              DefaultFOV       = 90.0f,
	                                           float                              FirstPersonFOV   = 78.0f,
	                                           float                              FirstPersonScale = 0.65f,
	                                           float                              BlendTime        = 0.25f);

	/** 配置并编译第三人称基础 Rig（BoomArm + 旋转解析输入槽 + 碰撞推挤 + 临界阻尼 + 镜头节点 + 平滑过渡；PositionDamping 为角频率 W0(rad/s)，0 表示关闭）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureThirdPersonRig(UCameraRigAsset*                   CameraRig,
	                                           const FCameraVariableBindingTable& VariableBindings,
	                                           FVector                            BoomOffset            = FVector(-340.0, 55.0, 68.0),
	                                           float                              DefaultFOV            = 90.0f,
	                                           float                              CollisionSphereRadius = 12.0f,
	                                           float                              PositionDamping       = 20.0f,
	                                           float                              BlendTime             = 0.25f);

	/** 配置并编译观战自由环绕 Rig（围绕目标自由旋转 + 防穿墙碰撞推挤 + 临界阻尼角频率 W0(rad/s)）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureSpectatorOrbitRig(UCameraRigAsset* CameraRig,
	                                              FVector          BoomOffset            = FVector(-380.0, 0.0, 75.0),
	                                              float            CollisionSphereRadius = 12.0f,
	                                              float            PositionDamping       = 18.0f,
	                                              float            BlendTime             = 0.25f);

	/** 配置并编译观战自由飞行 Rig（旋转解析 + 位置/旋转临界阻尼角频率 W0(rad/s) + 视场角节点）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureSpectatorFreeRig(UCameraRigAsset* CameraRig,
	                                             float            DefaultFOV      = 90.0f,
	                                             float            PositionDamping = 14.0f,
	                                             float            RotationDamping = 18.0f,
	                                             float            BlendTime       = 0.2f);

	/** 配置并编译 Global 修饰器 Rig（偏移 + 可选 FOV 覆写 + 可选后处理 + 进出混合时间）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureModifierRig(UCameraRigAsset* CameraRig,
	                                        FVector          TranslationOffset,
	                                        FRotator         RotationOffset,
	                                        float            OverrideFOV         = 0.0f,
	                                        float            EnterBlendTime      = 0.15f,
	                                        float            ExitBlendTime       = 0.2f,
	                                        bool             bEnablePostProcess  = false,
	                                        float            VignetteIntensity   = 0.0f,
	                                        float            ChromaticAberration = 0.0f);

	/** 配置并编译 Main 层独占运镜 Rig（环绕臂 + 旋转解析 + 碰撞保护 + 临界阻尼 + FOV + 可选后处理）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureShotRig(UCameraRigAsset* CameraRig,
	                                    FVector          BoomOffset,
	                                    FRotator         RotationOffset,
	                                    float            FieldOfView         = 80.0f,
	                                    float            PositionDamping     = 18.0f,
	                                    float            EnterBlendTime      = 0.2f,
	                                    float            ExitBlendTime       = 0.3f,
	                                    bool             bEnablePostProcess  = false,
	                                    float            VignetteIntensity   = 0.0f,
	                                    float            ChromaticAberration = 0.0f);

	/** 配置并编译 Main 层导演定向特写 Rig（完全覆盖玩家鼠标输入，依据锚点与聚焦目标定位机位 + 防穿墙 + FOV + 可选后处理；BlendTime=0 使用 PopBlend 硬切）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureDirectedShotRig(UCameraRigAsset* CameraRig,
	                                            FVector          LocalCameraOffset,
	                                            FVector          LookAtOffset,
	                                            float            TargetBlendAlpha            = 0.30f,
	                                            float            DutchRollDegrees            = -8.0f,
	                                            bool             bMirrorLateralByShotScalar  = true,
	                                            float            FieldOfView                 = 55.0f,
	                                            float            CollisionProbeRadius        = 12.0f,
	                                            float            EnterBlendTime              = 0.08f,
	                                            float            ExitBlendTime               = 0.15f,
	                                            bool             bEnablePostProcess          = false,
	                                            float            VignetteIntensity           = 0.0f,
	                                            float            ChromaticAberration         = 0.0f,
	                                            FName            AnchorSocketName            = NAME_None,
	                                            float            NearClippingPlane           = -1.0f);

	/** 配置并编译 Perlin 噪声包络 CameraShake 资产（位置 + 旋转复合震动）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigurePerlinShakeAsset(UCameraShakeAsset* ShakeAsset,
	                                             float              Duration          = 0.25f,
	                                             float              EaseInTime        = 0.03f,
	                                             float              EaseOutTime       = 0.15f,
	                                             FVector            LocationAmplitude = FVector(1.5, 2.0, 2.0),
	                                             float              LocationFrequency = 18.0f,
	                                             FRotator           RotationAmplitude = FRotator(0.8, 0.5, 0.4),
	                                             float              RotationFrequency = 22.0f);

	/** 配置并编译角色主 CameraAsset（装配 UHeroCameraDirector 与默认平滑入场过渡）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureHeroCameraAsset(UCameraAsset*            CameraAsset,
	                                            UCameraRigAsset*         FirstPersonRig,
	                                            UCameraRigAsset*         ThirdPersonRig,
	                                            UCameraRigAsset*         SpectatorOrbitRig,
	                                            UCameraCatalogDataAsset* CameraCatalog,
	                                            float                    DefaultBlendTime = 0.25f);

	/** 配置并编译单 Rig 相机资产（用于 CA_SpectatorFreeCamera 等自由摄影机资产）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera|Authoring", meta = (DevelopmentOnly))
	static UE_API bool ConfigureSingleRigCameraAsset(UCameraAsset*    CameraAsset,
	                                                 UCameraRigAsset* CameraRig,
	                                                 float            DefaultBlendTime = 0.2f);
};

#undef UE_API
