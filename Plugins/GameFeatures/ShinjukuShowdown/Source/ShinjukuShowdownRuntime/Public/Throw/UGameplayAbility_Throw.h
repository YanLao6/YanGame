#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "UGameplayAbility_Throw.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;
class UContextualAnimSceneAsset;
class UTargetingPreset;
struct FTargetingRequestHandle;

/** 在服务器选择一个邻近玩家并启动双人 Contextual Animation。 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_Throw : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer);

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle     Handle,
	                                    const FGameplayAbilityActorInfo*     ActorInfo,
	                                    const FGameplayAbilityActivationInfo ActivationInfo,
	                                    const FGameplayEventData*            TriggerEventData) override;
	//~End UGameplayAbility Interface

protected:
	/** Primary 为施术者，Secondary 为选中的玩家。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Throw")
	TObjectPtr<UContextualAnimSceneAsset> SceneAsset;

private:
	void OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);
	bool TryStartThrow(APawn& Primary, const TArray<AActor*>& Candidates) const;

	UPROPERTY()
	TObjectPtr<UTargetingPreset> TargetingPreset;

	// 即时请求也可能被子系统排队；旧回调不能结束新一轮激活。
	uint32 TargetingRequestSerial = 0;
};

#undef UE_API
