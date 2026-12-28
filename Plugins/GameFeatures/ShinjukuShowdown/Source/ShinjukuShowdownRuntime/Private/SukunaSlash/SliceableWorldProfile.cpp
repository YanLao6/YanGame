#include "SukunaSlash/SliceableWorldProfile.h"

#include "Engine/StaticMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SliceableWorldProfile)

ESliceSurfaceTier USliceableWorldProfile::ResolveSurfaceTier(
	const UStaticMesh* StaticMesh,
	const FName ComponentName,
	const FString& OwnerActorName,
	const USliceableBuildingProfile*& OutProfileOverride) const
{
	OutProfileOverride = nullptr;

	// 第一优先级：精确静态网格资产匹配
	if (StaticMesh != nullptr)
	{
		const FSoftObjectPath MeshPath(StaticMesh);
		for (const FSliceWorldAssetRule& Rule : AssetRules)
		{
			if (!Rule.ExactStaticMesh.IsNull() && Rule.ExactStaticMesh.ToSoftObjectPath() == MeshPath)
			{
				OutProfileOverride = Rule.BuildingProfileOverride;
				return Rule.Tier;
			}
		}
	}

	// 第二优先级：按顺序匹配静态网格名、组件名或宿主 Actor 名关键词（不区分大小写）
	const FString MeshName = (StaticMesh != nullptr) ? StaticMesh->GetName() : FString();
	const FString CompNameStr = ComponentName.IsNone() ? FString() : ComponentName.ToString();

	for (const FSliceWorldAssetRule& Rule : AssetRules)
	{
		if (Rule.NameContains.IsEmpty())
		{
			continue;
		}

		const bool bMatchMesh = !MeshName.IsEmpty() && MeshName.Contains(Rule.NameContains, ESearchCase::IgnoreCase);
		const bool bMatchComp = !CompNameStr.IsEmpty() && CompNameStr.Contains(Rule.NameContains, ESearchCase::IgnoreCase);
		const bool bMatchOwner = !OwnerActorName.IsEmpty() && OwnerActorName.Contains(Rule.NameContains, ESearchCase::IgnoreCase);

		if (bMatchMesh || bMatchComp || bMatchOwner)
		{
			OutProfileOverride = Rule.BuildingProfileOverride;
			return Rule.Tier;
		}
	}

	return DefaultFallbackTier;
}

bool USliceableWorldProfile::IsTargetBoundsWithinSliceSizeLimit(
	const FBox& TargetWorldBounds,
	const FWorldBoundedSlash& WorldSlash) const
{
	if (WorldSlash.bIgnoreMaxTargetSize || !TargetWorldBounds.IsValid)
	{
		return true;
	}

	const double MaxAxisCm = TargetWorldBounds.GetSize().GetMax();
	return MaxAxisCm <= static_cast<double>(MaxSliceableTargetSizeCm);
}
