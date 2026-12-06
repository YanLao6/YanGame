#pragma once

#include "NativeGameplayTags.h"

#define UE_API YANGAMEPLAY_API

namespace CameraGameplayTags
{
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Perspective_FirstPerson);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Perspective_ThirdPerson);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Perspective_Lock_FirstPerson);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Perspective_Lock_ThirdPerson);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_TogglePerspective);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InputTag_Spectate_Enter);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Cooldown_TogglePerspective);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_Execution_Orbit);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_DomainExpansion);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_LockOn_Duel);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shot_Death);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Modifier_ADS);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Modifier_Sprint);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Modifier_Slide);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Modifier_WallGrind);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Modifier_Grapple);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Fire_Rifle);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Fire_Shotgun);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Hit_Light);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Hit_Heavy);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Land_Heavy);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Blink_Snap);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Shake_Explosion);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Action_AimAtTarget);
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Camera_Action_AimAtKiller);

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(GameplayCue_Camera_Impulse);
}

#undef UE_API
