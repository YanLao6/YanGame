#include "WallDrag/WallDragConfigDataAsset.h"

#include "Camera/CameraGameplayTags.h"
#include "ContextualAnimSceneAsset.h"
#include "WallDrag/WallDragGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WallDragConfigDataAsset)

UWallDragConfigDataAsset::UWallDragConfigDataAsset()
{
	DragImpactCueTag       = WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Impact;
	DefaultScrapeCueTag    = WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Default;
	FlingCueTag            = WallDragGameplayTags::GameplayCue_ShinjukuShowdown_WallDrag_Fling;
	DragStepCameraShakeTag = CameraGameplayTags::Camera_Shake_Hit_Light;
	FlingCameraShakeTag    = CameraGameplayTags::Camera_Shake_Hit_Heavy;
}

UContextualAnimSceneAsset* UWallDragConfigDataAsset::ResolveDragLoopSceneAsset(const ESurfaceDragType SurfaceType) const
{
	if (SurfaceType == ESurfaceDragType::Ground)
	{
		if (IsValid(GroundDragSceneAsset))
		{
			return GroundDragSceneAsset;
		}
		return bUseWallSceneFallbackForGround ? WallDragLoopSceneAsset.Get() : nullptr;
	}

	if (SurfaceType == ESurfaceDragType::Wall)
	{
		return WallDragLoopSceneAsset;
	}

	return nullptr;
}

UContextualAnimSceneAsset* UWallDragConfigDataAsset::ResolveFlingSceneAsset(const ESurfaceDragType SurfaceType) const
{
	if (SurfaceType == ESurfaceDragType::Ground && IsValid(GroundFlingSceneAsset))
	{
		return GroundFlingSceneAsset;
	}
	return WallFlingSceneAsset;
}

FGameplayTag UWallDragConfigDataAsset::ResolveScrapeCueTag(const EPhysicalSurface SurfaceType) const
{
	if (const FGameplayTag* Found = SurfaceScrapeCueTags.Find(SurfaceType); Found && Found->IsValid())
	{
		return *Found;
	}
	return DefaultScrapeCueTag;
}
