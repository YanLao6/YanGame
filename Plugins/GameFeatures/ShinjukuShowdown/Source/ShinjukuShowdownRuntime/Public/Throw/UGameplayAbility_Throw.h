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
 * 输入触发的本地预测投技。客户端只检查是否存在可用目标，服务端独立选人并发起双人对齐。
 * 对齐和 Contextual Animation（CAS）由场景组件负责；能力根据施术者离场或对齐中止收尾。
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
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	//~End UGameplayAbility Interface

	/** Primary 为施术者，Secondary 为选中的玩家。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Throw")
	TObjectPtr<UContextualAnimSceneAsset> SceneAsset;

	/** 投技选人规则，按资产中配置的顺序执行选取、过滤和排序。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Throw")
	TObjectPtr<UTargetingPreset> TargetingPreset;

private:
	// 施术者离开当前 CAS 时，正常结束能力。
	UFUNCTION()
	void OnPrimaryLeftScene(UContextualAnimSceneActorComponent* SceneActorComponent);

	// 接到场景组件的对齐中止通知时，以取消状态结束能力。
	void   OnSceneAlignmentAborted();
	void   UnbindSceneCallbacks();

	// 只处理属于当前激活和当前 Avatar 的选人结果。
	void   OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);
	// 在权威端为双方创建 CAS 绑定，并提交对齐请求。
	bool   TryStartThrow(APawn& Primary, APawn& Secondary);

	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveSceneComponent;
	FDelegateHandle                                         AlignmentAbortedHandle;

	// 即时请求也可能被子系统排队；旧回调不能结束新一轮激活。
	uint32 TargetingRequestSerial = 0;
};

#undef UE_API
