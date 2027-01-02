#pragma once

#include "NativeGameplayTags.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 宿傩建筑斩击（SukunaSlash）原生 GameplayTag 声明，统一归属 ShinjukuShowdown 特性前缀。 */
namespace SukunaSlashGameplayTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_SukunaSlash);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_SukunaSlash);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Cooldown_ShinjukuShowdown_SukunaSlash);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_SukunaTimeSlow);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_SukunaTimeSlow);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_SlashArc);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_CutCrack);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_DebrisBurst);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_SurfaceScar);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_SkyscraperCollapse);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_TimeSlowStart);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_SukunaSlash_TimeSlowEnd);
}

#undef UE_API
