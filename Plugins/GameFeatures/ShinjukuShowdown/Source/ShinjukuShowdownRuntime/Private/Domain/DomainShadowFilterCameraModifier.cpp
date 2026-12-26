#include "Domain/DomainShadowFilterCameraModifier.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DomainShadowFilterCameraModifier)

DEFINE_LOG_CATEGORY_STATIC(LogDomainShadowFilter, Log, All);

namespace
{
	const FName ShadowIntensityParamName(TEXT("ShadowIntensity"));
	const FName VignetteStrengthParamName(TEXT("VignetteStrength"));
}

UDomainShadowFilterCameraModifier::UDomainShadowFilterCameraModifier(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// 使用自定义 FadeIn -> Hold -> FadeOut 包络，不叠加基类线性 Alpha 插值
	AlphaInTime = 0.0f;
	AlphaOutTime = 0.0f;
	Priority = 16;
	bDisabled = true;
}

void UDomainShadowFilterCameraModifier::StartShadowFilter(const FDomainTransitionStageConfig& Config)
{
	FadeInDuration = FMath::Max(Config.FilterFadeInDuration, 0.01f);
	HoldDuration = FMath::Max(Config.FilterHoldDuration, FadeInDuration);
	FadeOutDuration = FMath::Max(Config.FilterFadeOutDuration, 0.01f);
	TargetShadowIntensity = FMath::Clamp(Config.ShadowIntensity, 0.0f, 1.0f);
	TargetVignetteIntensity = FMath::Clamp(Config.VignetteIntensity, 0.0f, 2.0f);

	EnsureMaterialInstance(Config.ShadowFilterMaterial);

	ElapsedSeconds = 0.0f;
	CurrentFilterAlpha = 0.0f;
	FadeOutStartAlpha = 0.0f;
	FadeOutElapsed = 0.0f;
	bForcingFadeOut = false;
	bFilterRunning = true;

	EnableModifier();

	UE_LOGF(LogDomainShadowFilter, Log, "StartShadowFilter: FadeIn=%.2fs Hold=%.2fs FadeOut=%.2fs Material=%ls",
		FadeInDuration, HoldDuration, FadeOutDuration, *GetNameSafe(SourceMaterial));
}

void UDomainShadowFilterCameraModifier::StopShadowFilter(bool bImmediate)
{
	if (bImmediate)
	{
		bFilterRunning = false;
		bForcingFadeOut = false;
		CurrentFilterAlpha = 0.0f;
		ElapsedSeconds = 0.0f;
		FadeOutElapsed = 0.0f;
		if (FilterMID)
		{
			FilterMID->SetScalarParameterValue(ShadowIntensityParamName, 0.0f);
		}
		DisableModifier(true);
		UE_LOGF(LogDomainShadowFilter, Log, "StopShadowFilter: immediate stop");
		return;
	}

	if (bFilterRunning && !bForcingFadeOut)
	{
		bForcingFadeOut = true;
		FadeOutStartAlpha = CurrentFilterAlpha;
		FadeOutElapsed = 0.0f;
		UE_LOGF(LogDomainShadowFilter, Log, "StopShadowFilter: smooth fade out from alpha=%.2f", FadeOutStartAlpha);
	}
}

void UDomainShadowFilterCameraModifier::EvaluateFilterStep(float DeltaTime, float& OutPostProcessBlendWeight, FPostProcessSettings& OutPostProcessSettings)
{
	AdvanceEnvelope(DeltaTime);

	if (!bFilterRunning && CurrentFilterAlpha <= KINDA_SMALL_NUMBER)
	{
		OutPostProcessBlendWeight = 0.0f;
		return;
	}

	const float ClampedAlpha = FMath::Clamp(CurrentFilterAlpha, 0.0f, 1.0f);
	const float EffectiveShadow = ClampedAlpha * TargetShadowIntensity;

	OutPostProcessBlendWeight = ClampedAlpha;
	OutPostProcessSettings.bOverride_VignetteIntensity = true;
	OutPostProcessSettings.VignetteIntensity = FMath::Lerp(0.4f, TargetVignetteIntensity, ClampedAlpha);

	// 适度提升 Bloom 强度，令白爆与蓝白裂隙的高 HDR 自发光更具视觉冲击力
	OutPostProcessSettings.bOverride_BloomIntensity = true;
	OutPostProcessSettings.BloomIntensity = FMath::Lerp(0.675f, 1.35f, ClampedAlpha);

	if (FilterMID)
	{
		FilterMID->SetScalarParameterValue(ShadowIntensityParamName, EffectiveShadow);
		FilterMID->SetScalarParameterValue(VignetteStrengthParamName, TargetVignetteIntensity);
		OutPostProcessSettings.AddBlendable(FilterMID, 1.0f);
	}
	else
	{
		// 无材质配置时退化为原生暗化与微冷调，确保单测与极端缺失配置时行为完整
		const float GainScale = FMath::Lerp(1.0f, 0.14f, EffectiveShadow);
		OutPostProcessSettings.bOverride_ColorGain = true;
		OutPostProcessSettings.ColorGain = FVector4(GainScale * 0.92f, GainScale * 0.95f, GainScale * 1.05f, 1.0f);
	}
}

void UDomainShadowFilterCameraModifier::ModifyPostProcess(float DeltaTime, float& PostProcessBlendWeight, FPostProcessSettings& PostProcessSettings)
{
	EvaluateFilterStep(DeltaTime, PostProcessBlendWeight, PostProcessSettings);
}

void UDomainShadowFilterCameraModifier::EnsureMaterialInstance(UMaterialInterface* Material)
{
	if (!Material)
	{
		SourceMaterial = nullptr;
		FilterMID = nullptr;
		return;
	}

	if (SourceMaterial != Material || !FilterMID)
	{
		SourceMaterial = Material;
		FilterMID = UMaterialInstanceDynamic::Create(Material, this);
	}
}

void UDomainShadowFilterCameraModifier::AdvanceEnvelope(float DeltaTime)
{
	if (!bFilterRunning)
	{
		CurrentFilterAlpha = 0.0f;
		return;
	}

	const float SafeDelta = FMath::Max(DeltaTime, 0.0f);
	ElapsedSeconds += SafeDelta;

	if (bForcingFadeOut)
	{
		FadeOutElapsed += SafeDelta;
		const float FadeRatio = FMath::Clamp(FadeOutElapsed / FadeOutDuration, 0.0f, 1.0f);
		CurrentFilterAlpha = FadeOutStartAlpha * (1.0f - FadeRatio);
		if (FadeRatio >= 1.0f)
		{
			CurrentFilterAlpha = 0.0f;
			bFilterRunning = false;
			bForcingFadeOut = false;
			DisableModifier(true);
		}
		return;
	}

	if (ElapsedSeconds < FadeInDuration)
	{
		CurrentFilterAlpha = FMath::Clamp(ElapsedSeconds / FadeInDuration, 0.0f, 1.0f);
	}
	else if (ElapsedSeconds < HoldDuration)
	{
		CurrentFilterAlpha = 1.0f;
	}
	else
	{
		const float OverHold = ElapsedSeconds - HoldDuration;
		const float FadeRatio = FMath::Clamp(OverHold / FadeOutDuration, 0.0f, 1.0f);
		CurrentFilterAlpha = 1.0f - FadeRatio;
		if (FadeRatio >= 1.0f)
		{
			CurrentFilterAlpha = 0.0f;
			bFilterRunning = false;
			DisableModifier(true);
		}
	}
}
