#include "Camera/CameraCatalogDataAsset.h"

#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Services/CameraAction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CameraCatalogDataAsset)

bool UCameraCatalogDataAsset::FindShotConfig(FGameplayTag ShotTag, FCameraShotConfig& OutConfig) const
{
	if (!ShotTag.IsValid())
	{
		return false;
	}

	if (const FCameraShotConfig* Found = ShotConfigs.Find(ShotTag))
	{
		OutConfig = *Found;
		return true;
	}

	return false;
}

const UCameraShakeAsset* UCameraCatalogDataAsset::FindShakeAsset(FGameplayTag ShakeTag) const
{
	if (!ShakeTag.IsValid())
	{
		return nullptr;
	}

	if (const TObjectPtr<UCameraShakeAsset>* Found = ShakeAssets.Find(ShakeTag))
	{
		return Found->Get();
	}

	return nullptr;
}

const UCameraAction* UCameraCatalogDataAsset::FindActionTemplate(FGameplayTag ActionTag) const
{
	if (!ActionTag.IsValid())
	{
		return nullptr;
	}

	if (const TObjectPtr<UCameraAction>* Found = ActionTemplates.Find(ActionTag))
	{
		return Found->Get();
	}

	return nullptr;
}

FGameplayTag UCameraCatalogDataAsset::FindMoverModifierTag(FName MovementModeName) const
{
	if (MovementModeName.IsNone())
	{
		return FGameplayTag();
	}

	if (const FGameplayTag* Found = MoverModeModifierTags.Find(MovementModeName))
	{
		return *Found;
	}

	return FGameplayTag();
}

const TArray<FCameraParameterOverrideEntry>* UCameraCatalogDataAsset::FindParameterSetterPreset(FGameplayTag PresetTag) const
{
	if (!PresetTag.IsValid())
	{
		return nullptr;
	}

	if (const FCameraShotConfig* Found = ParameterSetterPresets.Find(PresetTag))
	{
		return &Found->ParameterOverrides;
	}

	if (const FCameraShotConfig* FoundShot = ShotConfigs.Find(PresetTag))
	{
		if (!FoundShot->ParameterOverrides.IsEmpty())
		{
			return &FoundShot->ParameterOverrides;
		}
	}

	return nullptr;
}

void UCameraCatalogDataAsset::GatherReferencedCameraRigs(TArray<UCameraRigAsset*>& OutRigs) const
{
	for (const TPair<FGameplayTag, FCameraShotConfig>& Pair : ShotConfigs)
	{
		if (Pair.Value.DefaultLayer == ECameraShotLayer::Main && Pair.Value.CameraRig)
		{
			OutRigs.AddUnique(Pair.Value.CameraRig.Get());
		}
	}
}
