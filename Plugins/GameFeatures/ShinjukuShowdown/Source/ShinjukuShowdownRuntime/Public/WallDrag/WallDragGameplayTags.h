#pragma once

#include "NativeGameplayTags.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 按墙摩擦（WallDrag）玩法原生 GameplayTag 声明，统一归属 ShinjukuShowdown 特性前缀。 */
namespace WallDragGameplayTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_WallDrag);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_WallDrag_Carry);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_WallDrag_WallDrag);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_WallDrag_GroundDrag);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_WallDrag_Fling);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_WallDrag);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_WallDrag_Active);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_WallDrag_Immunity);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Cooldown_ShinjukuShowdown_WallDrag);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_ShinjukuShowdown_WallDrag_FlingWindup);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_ShinjukuShowdown_WallDrag_FlingRelease);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_WallDrag_Impact);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Default);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Concrete);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Glass);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_WallDrag_Scrape_Metal);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_WallDrag_Fling);
}

#undef UE_API
