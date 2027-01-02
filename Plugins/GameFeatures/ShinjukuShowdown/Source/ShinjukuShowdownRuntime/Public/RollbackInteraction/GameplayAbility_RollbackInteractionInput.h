#pragma once

#include "CoreMinimal.h"
#include "MoverAbility/MoverInputAbility.h"

#include "GameplayAbility_RollbackInteractionInput.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/**
 * 零 RPC 本地回滚交互输入壳技能：
 * NetExecutionPolicy = LocalOnly，绝不发送 GAS ServerTryActivateAbility 或 TargetData；
 * 按下/松开仅本地通知 Avatar 上的 URollbackInteractionComponent 更新 FRollbackInteractionInputs，
 * 由 ChaosMover + NetworkPhysicsComponent 统一按纯玩家输入流上传并驱动双端预测与回滚。
 */
UCLASS(MinimalAPI, Blueprintable, BlueprintType)
class UGameplayAbility_RollbackInteractionInput : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_RollbackInteractionInput(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 绑定到 URollbackInteractionComponent::ActionConfigs 的槽位索引。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|RollbackInteraction", meta = (ClampMin = "0", ClampMax = "3"))
	uint8 ActionSlot = 0;

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UMoverInputAbility Interface

private:
	void ReleaseActionIfHeld();
	bool bActionHeldByAbility = false;
};

#undef UE_API
