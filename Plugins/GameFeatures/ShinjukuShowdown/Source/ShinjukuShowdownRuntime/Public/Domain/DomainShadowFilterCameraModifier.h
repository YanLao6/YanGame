#pragma once

#include "Camera/CameraModifier.h"
#include "CoreMinimal.h"
#include "Domain/DomainExpansionTypes.h"
#include "DomainShadowFilterCameraModifier.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMaterialInstanceDynamic;
class UMaterialInterface;

/**
 * 领域开场与结束阶段的本地黑色阴影氛围后处理修饰器。
 *
 * 挂载于参与者本端 APlayerCameraManager，按 FadeIn -> Hold -> FadeOut 包络驱动
 * 后处理材质参数与暗角压暗，并在淡出完成或主动停止后自动失活清理。
 */
UCLASS(MinimalAPI)
class UDomainShadowFilterCameraModifier : public UCameraModifier
{
	GENERATED_BODY()

public:
	UE_API UDomainShadowFilterCameraModifier(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 启动或重触发一次黑影滤镜包络演出（开场与结束共用）。 */
	UE_API void StartShadowFilter(const FDomainTransitionStageConfig& Config);

	/** 请求停止滤镜；bImmediate 为 true 时立即归零失活，否则按当前 FadeOutDuration 平滑淡出。 */
	UE_API void StopShadowFilter(bool bImmediate = false);

	/** 返回当前归一化滤镜权重 [0, 1]。 */
	float GetCurrentFilterAlpha() const { return CurrentFilterAlpha; }

	/** 返回当前是否处于活跃播放（含淡入/保持/淡出）状态。 */
	bool IsFilterActive() const { return bFilterRunning && !IsDisabled(); }

	/** 返回当前缓存的动态后处理材质实例（若配置了材质）。 */
	UMaterialInstanceDynamic* GetFilterMaterialInstance() const { return FilterMID; }

	/** 按给定步长推进包络并计算当前后处理权重与设置（供 ModifyPostProcess 与自动化测试复用）。 */
	UE_API void EvaluateFilterStep(float DeltaTime, float& OutPostProcessBlendWeight, FPostProcessSettings& OutPostProcessSettings);

	/** 供外部查询当前已播放时长（s）。 */
	float GetElapsedSeconds() const { return ElapsedSeconds; }

protected:
	//~Begin UCameraModifier Interface
	UE_API virtual void ModifyPostProcess(float DeltaTime, float& PostProcessBlendWeight, FPostProcessSettings& PostProcessSettings) override;
	//~End UCameraModifier Interface

private:
	// 按配置材质懒构建或重建动态材质实例
	void EnsureMaterialInstance(UMaterialInterface* Material);

	// 仅推进包络时间与 CurrentFilterAlpha
	void AdvanceEnvelope(float DeltaTime);

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> SourceMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FilterMID;

	float FadeInDuration = 0.25f;
	float HoldDuration = 1.15f;
	float FadeOutDuration = 0.35f;
	float TargetShadowIntensity = 0.92f;
	float TargetVignetteIntensity = 1.1f;

	float ElapsedSeconds = 0.0f;
	float CurrentFilterAlpha = 0.0f;
	float FadeOutStartAlpha = 0.0f;
	float FadeOutElapsed = 0.0f;
	bool bFilterRunning = false;
	bool bForcingFadeOut = false;
};

#undef UE_API
