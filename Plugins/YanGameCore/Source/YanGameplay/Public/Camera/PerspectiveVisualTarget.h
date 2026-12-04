#pragma once

#include "CoreMinimal.h"
#include "Camera/GameplayCameraTypes.h"
#include "UObject/Interface.h"
#include "PerspectiveVisualTarget.generated.h"

#define UE_API YANGAMEPLAY_API

class USkeletalMeshComponent;

/**
 * 视角表现目标接口。
 *
 * 解耦 UCameraStateComponent / UFirstPersonHeadCameraNode 与具体角色类，
 * 任意支持 1P/3P 表现切换的 Pawn 均可实现本接口。
 */
UINTERFACE(MinimalAPI)
class UPerspectiveVisualTarget : public UInterface
{
	GENERATED_BODY()
};

class IPerspectiveVisualTarget
{
	GENERATED_BODY()

public:
	/** 返回用于世界空间渲染、受击与投影的第三人称骨骼网格。 */
	virtual USkeletalMeshComponent* GetThirdPersonMesh() const = 0;

	/** 返回用于第一人称手臂与视角的骨骼网格。 */
	virtual USkeletalMeshComponent* GetFirstPersonMesh() const = 0;

	/** 返回第一人称眼位插槽名称。 */
	virtual FName GetFirstPersonEyeSocketName() const = 0;

	/** 本地视角表现已应用到网格后回调，供角色同步派生表现。 */
	virtual void OnPerspectiveVisualsApplied(ECameraPerspective LocalViewingPerspective) = 0;
};

#undef UE_API
