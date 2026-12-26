#pragma once

#include "NativeGameplayTags.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 领域展开（DomainExpansion）原生 GameplayTag 声明。 */
namespace DomainGameplayTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Event_ShinjukuShowdown_Domain_Start);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(PreDomainExpansion_Gojo);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(PreDomainExpansion_Sukuna);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_Domain_Expand);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_Domain_Gojo);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_ShinjukuShowdown_Domain_Sukuna);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ability_ShinjukuShowdown_Domain);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_Domain_Active);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_Domain_UnlimitedVoidOverload);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_Domain_MalevolentShrineTarget);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_Domain_Clash);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_ShinjukuShowdown_Domain_Burnout);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_Domain_Open);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_Domain_Shatter);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_ShinjukuShowdown_Domain_ShrineSlash);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_ShinjukuShowdown_DomainExpansion_FaceCloseup);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_ShinjukuShowdown_DomainExpansion_EyesCloseup);
}

#undef UE_API
