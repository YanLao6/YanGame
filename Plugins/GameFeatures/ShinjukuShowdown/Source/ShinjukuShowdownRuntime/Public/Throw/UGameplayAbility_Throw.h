#pragma once

#include "MoverAbility/MoverInputAbility.h"
#include "UGameplayAbility_Throw.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/**
 * 免费普通投的 GAS 输入适配器。命中、拆投和硬直只由物理帧规则判断。
 * 不支持添加 GAS 成本、冷却或基于当前 ASC Tag 的投技许可；这些规则需要纳入同步状态后才能回滚。
 * GAS 激活只负责本地按键采样，服务器不以异步到达的激活 RPC 再生成一次输入。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_Throw : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer);

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle     Handle,
	                                    const FGameplayAbilityActorInfo*     ActorInfo,
	                                    const FGameplayAbilityActivationInfo ActivationInfo,
	                                    const FGameplayEventData*            TriggerEventData) override;
	//~End UGameplayAbility Interface

	//~Begin UMoverInputAbility Interface
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface
};

#undef UE_API
