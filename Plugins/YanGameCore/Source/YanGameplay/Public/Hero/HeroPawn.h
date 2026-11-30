#pragma once

#include "Hero/YanPawn.h"
#include "HeroPawn.generated.h"


class UAbilitySystemComponent;
class UCharacterMoverComponent;
class UModularPawnComponent_CharacterParts;
class UNetworkPhysicsSettingsComponent;
class USpringArmComponent;
enum class EStanceMode : uint8;

/** 使用 Mover 和双骨骼网格的第一、第三人称英雄 Pawn。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API AHeroPawn : public AYanPawn
{
	GENERATED_BODY()

public:
	explicit AHeroPawn(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UNetworkPhysicsSettingsComponent> NetworkPhysicsSettingsComponent;

	/** 主骨骼，负责动画求值、Gameplay 插槽、命中和投影。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<USkeletalMeshComponent> SkeletalMesh;

	/** 仅拥有者可见；不参与命中，以主骨骼为 LeaderPose。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<USkeletalMeshComponent> FirstPersonMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UGameplayCameraComponent> GameplayCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UGameplayCameraComponent> FirstPersonCamera;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Person")
	float ThirdPersonArmLength = 380.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Person")
	FVector CameraSocketOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Person")
	bool bThirdPerson = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Crouch")
	float CrouchCameraOffsetZ = -44.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Crouch", meta = (ClampMin = "0"))
	float CrouchCameraBlendSpeed = 8.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|ADS")
	float ADSFieldOfView = 70.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|ADS", meta = (ClampMin = "0"))
	float ADSBlendSpeed = 10.f;

	/** 切换相机和拥有者看到的网格。 */
	UFUNCTION(BlueprintCallable, Category = "Camera|Person")
	void SetThirdPerson(bool bInThirdPerson);

	/** 在两个视角之间切换。 */
	UFUNCTION(BlueprintCallable, Category = "Camera|Person")
	void TogglePersonPerspective();

	/** 同时更新镜头过渡目标和武器散布使用的 GAS 标签。 */
	UFUNCTION(BlueprintCallable, Category = "Camera|ADS")
	void SetADS(bool bInADS);

	/** 返回插值后的瞄准程度。 */
	UFUNCTION(BlueprintPure, Category = "Camera|ADS")
	float GetADSAlpha() const { return CurrentADSAlpha; }

	/** 返回插值后的姿态高度偏移。 */
	UFUNCTION(BlueprintPure, Category = "Camera|Crouch")
	float GetStanceCameraOffsetZ() const { return CurrentCameraOffsetZ; }

	/** 当前是否使用第一人称视角。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Anim")
	bool IsFirstPersonView() const { return !bThirdPerson; }

protected:
	//~Begin AActor Interface
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	//~End AActor Interface

	//~Begin APawn Interface
	virtual void NotifyRestarted() override;
	//~End APawn Interface

	//~Begin AYanPawn Interface
	virtual USkeletalMeshComponent* GetGameplayMesh_Implementation() override;
	virtual void ActivateGameplayCamera() override;
	//~End AYanPawn Interface

private:
	void SetupFirstPersonMeshFollower();
	void ApplyPerspectiveToCharacterParts();
	void RefreshStanceCameraTarget();
	void RefreshADSTag();

	UFUNCTION()
	void HandleStanceChanged(EStanceMode OldStance, EStanceMode NewStance);

	UFUNCTION()
	void HandleCharacterPartsChanged(UModularPawnComponent_CharacterParts* ComponentWithChangedParts);

	TWeakObjectPtr<UCharacterMoverComponent> CharacterMover;
	TWeakObjectPtr<UModularPawnComponent_CharacterParts> CharacterPartsComp;
	TWeakObjectPtr<UAbilitySystemComponent> TaggedAbilitySystem;
	float CurrentCameraOffsetZ = 0.f;
	float TargetCameraOffsetZ = 0.f;
	float CurrentADSAlpha = 0.f;
	float TargetADSAlpha = 0.f;
	bool bCrouchStance = false;
};

