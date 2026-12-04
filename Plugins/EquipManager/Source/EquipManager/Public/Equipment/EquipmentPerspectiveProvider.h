#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "EquipmentPerspectiveProvider.generated.h"

#define UE_API EQUIPMANAGER_API

class USkeletalMeshComponent;

/** 为装备与武器系统提供本地视角、瞄准度及 1P/3P 附着网格的解耦查询接口。 */
UINTERFACE(MinimalAPI)
class UEquipmentPerspectiveProvider : public UInterface
{
	GENERATED_BODY()
};

class IEquipmentPerspectiveProvider
{
	GENERATED_BODY()

public:
	/** 当前本地观察视角下是否按第一人称渲染该角色的装备。 */
	virtual bool IsEquipmentFirstPersonViewed() const = 0;

	/** 返回当前瞄准混合权重（0~1）。 */
	virtual float GetEquipmentAimingAlpha() const = 0;

	/** 按是否第一人称返回对应的骨骼附着网格；缺省返回空指针。 */
	virtual USkeletalMeshComponent* GetEquipmentAttachMesh(bool bFirstPerson) const = 0;
};

#undef UE_API
