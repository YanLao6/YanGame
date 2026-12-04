#pragma once

#include "Camera/PerspectiveVisualTarget.h"
#include "Hero/YanPawn.h"
#include "HeroPawn.generated.h"

#define UE_API YANGAMEPLAY_API

class UGameplayCameraComponent;
class UModularPawnComponent_CharacterParts;
class UNetworkPhysicsSettingsComponent;

/** 使用 Mover、双骨骼网格与托管 GameplayCamera 的第一、第三人称英雄 Pawn。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class AHeroPawn : public AYanPawn, public IPerspectiveVisualTarget
{
	GENERATED_BODY()

public:
	UE_API explicit AHeroPawn(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UNetworkPhysicsSettingsComponent> NetworkPhysicsSettingsComponent;

	/** 主骨骼，负责动画求值、Gameplay 插槽、命中和投影。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<USkeletalMeshComponent> SkeletalMesh;

	/** 仅观察者可见的第一人称骨骼；不参与命中，默认以主骨骼为 LeaderPose。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<USkeletalMeshComponent> FirstPersonMesh;

	/** 托管到 AGameplayCameraManager 的核心玩法相机组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UGameplayCameraComponent> GameplayCamera;

	/** 第一人称眼位插槽名，供 UFirstPersonHeadCameraNode 与视角切换距离判定使用。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	FName FirstPersonEyeSocketName = TEXT("FPCamera");

	/** 切换偏好视角，内部转发至 UCameraStateComponent。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetThirdPerson(bool bInThirdPerson);

	/** 在第一人称与第三人称偏好之间切换，内部转发至 UCameraStateComponent。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void TogglePersonPerspective();

	/** 设置开镜瞄准意图，内部转发至 UCameraStateComponent。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|Camera")
	UE_API void SetADS(bool bInADS);

	/** 返回平滑后的瞄准权重（0~1）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API float GetADSAlpha() const;

	/** 返回平滑后的蹲伏/滑铲姿态高度偏移（Z）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Camera")
	UE_API float GetStanceCameraOffsetZ() const;

	/** 当前本地观察视角是否为第一人称。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Anim")
	UE_API bool IsFirstPersonView() const;

	//~Begin IPerspectiveVisualTarget Interface
	UE_API virtual USkeletalMeshComponent* GetThirdPersonMesh() const override;
	UE_API virtual USkeletalMeshComponent* GetFirstPersonMesh() const override;
	UE_API virtual FName GetFirstPersonEyeSocketName() const override;
	UE_API virtual void OnPerspectiveVisualsApplied(ECameraPerspective LocalViewingPerspective) override;
	//~End IPerspectiveVisualTarget Interface

protected:
	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

	//~Begin AYanPawn Interface
	UE_API virtual USkeletalMeshComponent* GetGameplayMesh_Implementation() override;
	//~End AYanPawn Interface

private:
	void SetupFirstPersonMeshFollower();

	UFUNCTION()
	void HandleCharacterPartsChanged(UModularPawnComponent_CharacterParts* ComponentWithChangedParts);

	TWeakObjectPtr<UModularPawnComponent_CharacterParts> CharacterPartsComp;
};

#undef UE_API

