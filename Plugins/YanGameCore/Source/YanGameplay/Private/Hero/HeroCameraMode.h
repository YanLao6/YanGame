#pragma once

#include "ModalCameraMode.h"
#include "HeroCameraMode.generated.h"

/** 使用英雄 Pawn 的视角挂点计算默认镜头。 */
UCLASS()
class UHeroCameraMode : public UModalCameraMode
{
	GENERATED_BODY()

protected:
	virtual void UpdateView(float DeltaTime) override;
};
