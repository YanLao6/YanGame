#pragma once

#include "MoverAbility/MoverInputAbility.h"

#include "BasicMoverAbilities.generated.h"

#define UE_API YANGAMEMOVER_API

class UGameplayEffect;

/** 向预测输入写入跳跃脉冲和持续状态。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverJumpInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	bool bJumpPressed = false;
	bool bJumpJustPressed = false;
};

/** 每次完整按键切换一次蹲伏。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverCrouchInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	//~End UMoverInputAbility Interface
};

/** 按住时同时表达滑铲、蹲伏和脱墙意图。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverSlideInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverSlideInputAbility();

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	void SetCrouchIntent(bool bWantsToCrouch);
	bool bSlidePressed = false;
};

/** 锁存疾跑请求，直到仿真确认已起跑才消费。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverSprintInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverSprintInputAbility();

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	bool bPendingSprintStart = false;
};

/** 提交一次鉴权过的空中冲刺脉冲；条件、方向和速度由仿真裁决。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverAirDashInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverAirDashInputAbility();

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	int32 PendingDashRequestId = 0;
	int32 PendingDashActivationId = 0;
};

/** 扫描瞬移终点并作为鉴权脉冲提交给仿真。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverBlinkInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverBlinkInputAbility();

	/** 沿水平视线扫描的最大距离。 */
	UPROPERTY(EditDefaultsOnly, Category = "Blink", meta = (ClampMin = "0", ForceUnits = "cm"))
	float BlinkDistance = 900.f;

	/** 服务端确认瞬移完成后施加的收招效果，留空时不施加。 */
	UPROPERTY(EditDefaultsOnly, Category = "Blink")
	TSubclassOf<UGameplayEffect> RecoveryEffect;

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void OnMoverComponentSetNative(UMoverComponent* OldMoverComp, UMoverComponent* NewMoverComp) override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	UFUNCTION()
	void ApplyBlinkRecovery(int32 RequestId);

	int32 PendingBlinkRequestId = 0;
	int32 PendingBlinkActivationId = 0;
	FVector PendingTargetPoint = FVector::ZeroVector;
};

/** 通过能力资产标签参与钩锁技能的 GAS 取消关系。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverGrappleCancelInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverGrappleCancelInputAbility();

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void K2_InputReleased_Implementation() override;
	//~End UMoverInputAbility Interface
};

#undef UE_API
