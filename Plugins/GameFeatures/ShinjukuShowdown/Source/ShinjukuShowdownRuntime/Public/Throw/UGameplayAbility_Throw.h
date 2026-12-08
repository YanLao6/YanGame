#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "ContextualAnimTypes.h"
#include "Engine/TimerHandle.h"
#include "UGameplayAbility_Throw.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AActor;
class APawn;
class UAbilitySystemComponent;
class UContextualAnimSceneActorComponent;
class UContextualAnimSceneAsset;
class UMoverComponent;
class UMoverContextualAnimSceneActorComponent;
class UTargetingPreset;
struct FMoverAuxStateContext;
struct FMoverSyncState;
struct FTargetingRequestHandle;

/**
 * 输入触发的本地预测投技。客户端只检查是否存在可用目标，服务端独立选人、计算双人对齐位姿，
 * 等待双方 ChaosMover 确认落位后再启动 Contextual Animation（CAS），并根据施术者离场或对齐中止收尾。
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

	// 权威端等待施术者 ChaosMover 推进至客户端按键对应的物理帧后再执行选人。
	UFUNCTION()
	void OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	void UnbindSceneCallbacks();

	// 权威端轮询双方 ChaosMover 落位状态，就绪后正式启动 CAS，超时或失效时中止。
	void PollThrowAlignment();
	// 取消尚未进场的双人落位并清理轮询状态。
	void CancelPendingThrowAlignment();

	// 权威端收到客户端上报的物理帧戳后，按需等待 Mover 推进到目标帧再执行选人。
	void OnActivationTargetDataSet(const FGameplayAbilityTargetDataHandle& TargetDataHandle, FGameplayTag ApplicationTag, uint32 RequestSerial);
	// 等待 TargetData 或物理帧推进超时时的兜底回调，立即按当前位姿执行选人。
	void OnTargetingSyncTimeout(uint32 RequestSerial);
	// 清理权威端尚未进入选人阶段的帧对齐等待状态与委托。
	void CancelPendingTargetingSync();
	// 发起实际的 TargetingSystem 选人请求。
	void ExecuteThrowTargeting(uint32 RequestSerial);

	// 只处理属于当前激活和当前 Avatar 的选人结果。
	void OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);
	// 在权威端为双方创建 CAS 绑定、计算对齐位姿并提交双人落位请求。
	bool TryStartThrow(APawn& Primary, APawn& Secondary);

	UPROPERTY(Transient)
	FContextualAnimSceneBindings PendingThrowBindings;

	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveSceneComponent;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> PendingPrimaryComponent;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> PendingSecondaryComponent;
	TWeakObjectPtr<UAbilitySystemComponent>                 PendingTargetDataAbilitySystem;
	TWeakObjectPtr<UMoverComponent>                         PendingFrameWaitMover;
	FDelegateHandle                                         PendingTargetDataDelegateHandle;
	FGameplayAbilitySpecHandle                              PendingTargetDataSpecHandle;
	FPredictionKey                                          PendingTargetDataPredictionKey;
	FTimerHandle                                            TargetDataWaitTimer;
	FTimerHandle                                            FrameWaitTimer;
	FTimerHandle                                            AlignmentTimer;
	double                                                  AlignmentDeadline             = 0.0;
	int32                                                   PendingTargetServerFrame      = INDEX_NONE;
	uint32                                                  PendingTargetingRequestSerial = 0;

	// 即时请求也可能被子系统排队；旧回调不能结束新一轮激活。
	uint32 TargetingRequestSerial = 0;
};

#undef UE_API
