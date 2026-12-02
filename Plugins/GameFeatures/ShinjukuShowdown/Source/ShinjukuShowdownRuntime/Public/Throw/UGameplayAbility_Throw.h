#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "UGameplayAbility_Throw.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UContextualAnimSceneActorComponent;
class UContextualAnimSceneAsset;
class UMoverContextualAnimSceneActorComponent;
class UTargetingPreset;
struct FTargetingRequestHandle;

/** 
 * 客户端检查投技目标，服务器独立选人并发起双人对齐和 Contextual Animation。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_Throw : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_Throw(const FObjectInitializer& ObjectInitializer);

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle,
	                                       const FGameplayAbilityActorInfo* ActorInfo,
	                                       const FGameplayTagContainer*     SourceTags           = nullptr,
	                                       const FGameplayTagContainer*     TargetTags           = nullptr,
	                                       FGameplayTagContainer*           OptionalRelevantTags = nullptr) const override;
	//~End UGameplayAbility Interface

	/** Primary 为施术者，Secondary 为选中的玩家。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Throw")
	TObjectPtr<UContextualAnimSceneAsset> SceneAsset;

private:
	UFUNCTION()
	void OnPrimaryLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent);

	void OnSceneAlignmentAborted();
	void UnbindSceneCallbacks();
	void OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);
	APawn* FindThrowTarget(const APawn& Primary, const TArray<AActor*>& Candidates) const;
	bool TryStartThrow(APawn& Primary, APawn& Secondary);

	UPROPERTY()
	TObjectPtr<UTargetingPreset> TargetingPreset;

	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveSceneComponent;
	FDelegateHandle AlignmentAbortedHandle;

	// 即时请求也可能被子系统排队；旧回调不能结束新一轮激活。
	uint32 TargetingRequestSerial = 0;
};

#undef UE_API
