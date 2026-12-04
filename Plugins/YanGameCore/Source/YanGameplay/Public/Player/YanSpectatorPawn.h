// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "Blueprint/UserWidget.h"
#include "CoreMinimal.h"
#include "GameFramework/SpectatorPawn.h"
#include "GameplayTagContainer.h"
#include "UIExtensionSystem.h"

#include "YanSpectatorPawn.generated.h"

#define UE_API YANGAMEPLAY_API

class AYanPlayerController;
class UDoubleCameraVariable;
class UGameplayCameraComponent;
class UInputAction;
class UInputMappingContext;
class UUserWidget;

/**
 * 观战摄影机 Pawn。
 *
 * 仅存在于本地客户端且不参与复制，挂载托管 GameplayCameraComponent（CA_SpectatorFreeCamera），
 * 承载自由飞行阻尼/调速/调 FOV、观战模式循环、环绕调距、准星锁人与目标切换的 EnhancedInput 路由。
 */
UCLASS(MinimalAPI, Blueprintable)
class AYanSpectatorPawn : public ASpectatorPawn
{
	GENERATED_BODY()

public:
	UE_API explicit AYanSpectatorPawn(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 返回当前自由飞行摄影机 FOV。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Spectate")
	float GetFreeCamFOV() const { return CurrentFreeCamFOV; }

	/** 返回当前自由飞行基准移速。 */
	UFUNCTION(BlueprintPure, Category = "Yan|Spectate")
	float GetCurrentBaseMoveSpeed() const { return BaseFreeMoveSpeed; }

	/** 托管到 AGameplayCameraManager 的自由飞行相机组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UGameplayCameraComponent> GameplayCamera;

protected:
	//~Begin AActor Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void Tick(float DeltaSeconds) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End AActor Interface

	//~Begin APawn Interface
	UE_API virtual void PawnClientRestart() override;
	UE_API virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	//~End APawn Interface

	/**
	 * 观战期间生效的输入映射，随本 Pawn 的生灭增删。
	 *
	 * 优先级须高于角色映射：进入观战不会清空角色映射，同键位会被前者遮蔽。
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TArray<TObjectPtr<UInputMappingContext>> SpectateInputMappings;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	int32 SpectateInputPriority = 100;

	/** 水平移动，X 为左右、Y 为前后。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> MoveAction;

	/** 视角转动，X 为偏航、Y 为俯仰。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> LookAction;

	/** 世界空间升降。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> MoveVerticalAction;

	/** 按住加速。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> SprintAction;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> NextTargetAction;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> PreviousTargetAction;

	/** 在跟随目标与自由视角之间切换。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> ToggleFreeCameraAction;

	/** 在镜像 / 自由环绕 / 自由飞行之间循环切换观战模式。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> CycleViewModeAction;

	/** 滚轮调节自由飞行速度（OrbitTarget 模式下自动改为调节环绕距离）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> AdjustSpeedAction;

	/** 调节自由飞行摄影机 FOV（缩放焦距）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> AdjustFOVAction;

	/** 自由视角下对准星指向的玩家进行快速锁定观战。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> LockOnCrosshairTargetAction;

	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|Input")
	TObjectPtr<UInputAction> LeaveSpectateAction;

	/** 加速时的速度倍率。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "1.0"))
	float SprintSpeedMultiplier = 4.0f;

	/** 自由飞行最低移动速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "50.0"))
	float MinMoveSpeed = 200.0f;

	/** 自由飞行最高移动速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "100.0"))
	float MaxMoveSpeed = 6000.0f;

	/** 每格滚轮调节自由飞行速度的乘数步进。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "1.01"))
	float SpeedStepMultiplier = 1.25f;

	/** 自由飞行速度切换平滑速率。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "0.0"))
	float SpeedInterpRate = 12.0f;

	/** 自由飞行最小视场角（度）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "10.0", ClampMax = "150.0"))
	float FreeCamMinFOV = 30.0f;

	/** 自由飞行最大视场角（度）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "10.0", ClampMax = "150.0"))
	float FreeCamMaxFOV = 120.0f;

	/** 自由飞行默认视场角（度）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "10.0", ClampMax = "150.0"))
	float DefaultFreeCamFOV = 90.0f;

	/** 单次 FOV 调节步进（度）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "0.5"))
	float FreeCamFOVStep = 5.0f;

	/** OrbitTarget 模式下滚轮调节环绕距离步进（cm）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "5.0"))
	float OrbitDistanceStep = 40.0f;

	/** 准星快速锁定观战目标的最大检测距离（cm）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate", meta = (ClampMin = "500.0"))
	float CrosshairLockDistance = 20000.0f;

	/** 可选绑定到 CA_SpectatorFreeCamera 的双精度 FOV 变量，用于平滑驱动自由摄影机 FOV。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate")
	TObjectPtr<UDoubleCameraVariable> FreeCamFOVVariable;

	/** 观战界面，随本 Pawn 插入/撤出 HUD 扩展点；留空则不显示界面。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|UI")
	TSubclassOf<UUserWidget> SpectateWidgetClass;

	/**
	 * 观战界面挂载的 HUD 扩展点。
	 *
	 * 观战条是叠加在 HUD 上的元素而非独立界面，走扩展点而非 CommonUI 层栈：
	 * 层栈一次只显示栈顶，压进去会与 HUD 互相顶掉。
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Spectate|UI", meta = (Categories = "HUD.Slot"))
	FGameplayTag SpectateWidgetSlot;

private:
	void Input_Move(const struct FInputActionValue& InputActionValue);
	void Input_Look(const struct FInputActionValue& InputActionValue);
	void Input_MoveVertical(const struct FInputActionValue& InputActionValue);
	void Input_SprintStart();
	void Input_SprintStop();
	void Input_NextTarget();
	void Input_PreviousTarget();
	void Input_ToggleFreeCamera();
	void Input_CycleViewMode();
	void Input_AdjustSpeed(const struct FInputActionValue& InputActionValue);
	void Input_AdjustFOV(const struct FInputActionValue& InputActionValue);
	void Input_LockOnCrosshairTarget();
	void Input_LeaveSpectate();

	AYanPlayerController* GetYanPlayerController() const;
	bool CanAcceptFreeCameraMovement() const;
	void SyncFreeCameraVariables();

	// 观战输入映射的增删，仅对本地控制端有意义
	void ApplySpectateInputMappings(bool bApply);

	void RegisterSpectateWidget();
	void UnregisterSpectateWidget();

	float BaseFreeMoveSpeed = 1200.0f;
	float CurrentFreeCamFOV = 90.0f;
	bool bSprinting = false;

	FUIExtensionHandle SpectateWidgetHandle;
};

#undef UE_API
