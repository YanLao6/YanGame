#pragma once

#include "Core/CameraDirector.h"
#include "Core/CameraNode.h"
#include "Directors/BlueprintCameraDirector.h"
#include "Nodes/Utility/BlueprintCameraNode.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "HeroCamera.generated.h"

/** 根据英雄当前视角选择 Camera Rig；第三人称 Rig 未配置时使用第一人称 Rig。 */
UCLASS(EditInlineNew, BlueprintType)
class YANGAMEPLAY_API UHeroCameraDirector : public UCameraDirector
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> FirstPersonRig;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> ThirdPersonRig;

protected:
	//~Begin UCameraDirector Interface
	virtual FCameraDirectorEvaluatorPtr OnBuildEvaluator(FCameraDirectorEvaluatorBuilder& Builder) const override;
	virtual void OnGatherRigUsageInfo(FCameraDirectorRigUsageInfo& UsageInfo) const override;
	//~End UCameraDirector Interface
};

/** 把视场角、画幅约束和可选近裁剪面写入 Rig 的 CameraPose。 */
UCLASS(BlueprintType, meta = (CameraNodeCategories = "Common"))
class YANGAMEPLAY_API UHeroLensCameraNode : public UCameraNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float FieldOfView = 90.f;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bApplyADSFieldOfView = true;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bConstrainAspectRatio = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float NearClippingPlane = -1.f;

protected:
	//~Begin UCameraNode Interface
	virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/** 从第一人称骨骼求取眼位；无法取骨骼时按 Mesh 原点和姿态偏移退化。 */
UCLASS(BlueprintType, meta = (CameraNodeCategories = "Transform"))
class YANGAMEPLAY_API UFirstPersonHeadCameraNode : public UCameraNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FName HeadSocketName = TEXT("head");

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FVector EyeOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bInheritHeadRotation = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FRotator HeadRotationCorrection = FRotator::ZeroRotator;

protected:
	//~Begin UCameraNode Interface
	virtual FCameraNodeEvaluatorPtr OnBuildEvaluator(FCameraNodeEvaluatorBuilder& Builder) const override;
	//~End UCameraNode Interface
};

/** 保持已有相机资产的 Blueprint 求值器类型及序列化字段。 */
UCLASS(Blueprintable)
class YANGAMEPLAY_API UCompatibleHeroCameraDirector : public UBlueprintCameraDirectorEvaluator
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> FirstPersonRig;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	TObjectPtr<UCameraRigAsset> ThirdPersonRig;

	virtual void ProcessEvent(UFunction* Function, void* Parameters) override;
	virtual UWorld* GetWorld() const override;
};

UCLASS(Blueprintable, EditInlineNew)
class YANGAMEPLAY_API UCompatibleHeroLensNode : public UBlueprintCameraNodeEvaluator
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float FieldOfView = 90.f;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bApplyADSFieldOfView = true;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bConstrainAspectRatio = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	float NearClippingPlane = -1.f;

	virtual void ProcessEvent(UFunction* Function, void* Parameters) override;
	virtual UWorld* GetWorld() const override;
};

UCLASS(Blueprintable, EditInlineNew)
class YANGAMEPLAY_API UCompatibleFirstPersonHeadNode : public UBlueprintCameraNodeEvaluator
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FName HeadSocketName = TEXT("head");

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FVector EyeOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	bool bInheritHeadRotation = false;

	UPROPERTY(EditAnywhere, Category = "Yan|Camera")
	FRotator HeadRotationCorrection = FRotator::ZeroRotator;

	virtual void ProcessEvent(UFunction* Function, void* Parameters) override;
	virtual UWorld* GetWorld() const override;
};
