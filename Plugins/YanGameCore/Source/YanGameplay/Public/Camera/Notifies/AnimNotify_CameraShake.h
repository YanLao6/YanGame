#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Camera/CameraTypes.h"
#include "GameplayTagContainer.h"
#include "AnimNotify_CameraShake.generated.h"

#define UE_API YANGAMEPLAY_API

/**
 * 动画瞬时震屏通知。
 *
 * 按 ShakeTag 查询角色镜头目录并在本地正在观看该角色（玩家本人或观战者）的客户端播放 UCameraShakeAsset。
 */
UCLASS(MinimalAPI, Blueprintable, meta = (DisplayName = "Camera Shake (GameplayCameras)"))
class UAnimNotify_CameraShake : public UAnimNotify
{
	GENERATED_BODY()

public:
	/** 震屏目录标签（Camera.Shake.*）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (Categories = "Camera.Shake"))
	FGameplayTag ShakeTag;

	/** 震屏振幅缩放系数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (ClampMin = "0.0"))
	float Scale = 1.0f;

	/** 震屏求值空间。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	ECameraShakePlaySpace PlaySpace = ECameraShakePlaySpace::CameraLocal;

	//~Begin UAnimNotify Interface
	UE_API virtual void Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;
	UE_API virtual FString GetNotifyName_Implementation() const override;
	//~End UAnimNotify Interface
};

#undef UE_API
