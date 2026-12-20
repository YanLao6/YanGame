#pragma once

#include "Abilities/StateMachine/AbilityStateTypes.h"
#include "Abilities/YanGameplayAbility.h"
#include "ActiveGameplayEffectHandle.h"
#include "GameplayTagContainer.h"

#include "AbilityStateBase.generated.h"

#define UE_API YANGAMEPLAY_API

class UAbilityStateTransition;
class UGameplayEffect;
class UInteractionSessionComponent;

/**
 * 多阶段交互状态机单阶段状态能力基类。
 *
 * 持有当前阶段的 StateTag、内联转换器列表 Transitions[] 及本阶段局部 GE；
 * 提供无空窗 TransitionToState（交接载荷并激活下一状态，结束自身时不释放会话共享资源）与 FinishSession（彻底收尾清理）；
 * 外部异常取消且非切换交接中时自动触发 Session->AbortSession 兜底清理。
 */
UCLASS(MinimalAPI, Abstract, Blueprintable)
class UAbilityStateBase : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API explicit UAbilityStateBase(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 返回当前状态能力对应的状态标签。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	FGameplayTag GetStateTag() const { return StateTag; }

	/** 返回当前绑定的交互会话组件。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	UInteractionSessionComponent* GetInteractionSession() const { return ActiveSession.Get(); }

	/** 当前状态是否正处于向下一状态交接的过程中。 */
	bool IsTransitioning() const { return bIsTransitioning; }

	/** 由 UInteractionSessionComponent 每帧调用，驱动状态逻辑与 Transitions[] 评估。 */
	UE_API void TickState(float DeltaTime);

	/**
	 * 无空窗流转至下一状态：保留会话共享资源，将 Payload 写入待消费槽并经 GameplayEvent 激活下一状态后结束自身。
	 */
	UE_API bool TransitionToState(const FGameplayTag& NextStateTag, const FAbilityStateTransitionPayload& Payload = FAbilityStateTransitionPayload());

	/** 供转换器发起带拦截钩子的切换请求，允许子类在流转前补充载荷或触发同步收尾。 */
	UE_API bool RequestTransitionFrom(const UAbilityStateTransition* Transition, FGameplayTag NextStateTag, FAbilityStateTransitionPayload Payload = FAbilityStateTransitionPayload());

	/** 彻底结束本次交互会话并结束当前状态能力。 */
	UE_API void FinishSession(bool bWasAborted = false, const TCHAR* Reason = TEXT("Completed"));

	/** 由 UInteractionSessionComponent::AbortSession 调用，执行本状态中止清理并结束能力。 */
	UE_API void HandleSessionAborted();

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	/** 子类覆写：状态正式进入并消费完上一阶段切换载荷后调用。 */
	UE_API virtual void OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload);

	/** 子类覆写：状态处于活跃期间每帧调用（在 Transitions[] 评估之前执行）。 */
	UE_API virtual void OnStateTick(UInteractionSessionComponent* Session, float DeltaTime);

	/** 子类覆写：状态退出时调用；bIsTransitioningOut 为 true 表示正常流转至下一状态，false 表示收尾或中止。 */
	UE_API virtual void OnStateExit(UInteractionSessionComponent* Session, bool bWasCancelled, bool bIsTransitioningOut);

	/**
	 * 子类覆写：某个转换器请求切换前触发，可补充/改写 NextStateTag 与 Payload；
	 * 返回 false 表示子类已接管本次切换（例如先同步停止底层移动并由其回调完成流转）。
	 */
	UE_API virtual bool HandleTransitionRequested(const UAbilityStateTransition* Transition, FGameplayTag& InOutNextStateTag, FAbilityStateTransitionPayload& InOutPayload);

	/** 辅助函数：在子类构造函数中为 StateTag 注册默认 GameplayEvent 触发器。 */
	UE_API void RegisterDefaultStateTrigger(const FGameplayTag& InStateTag);

	/** 当前状态能力的标识标签（用于 AssetTags、AbilityTriggers 与 TransitionToState 路由）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|StateMachine")
	FGameplayTag StateTag;

	/** 内联配置于状态蓝图中的轻量状态转换器列表（按顺序评估）。 */
	UPROPERTY(EditDefaultsOnly, Instanced, BlueprintReadOnly, Category = "Yan|StateMachine")
	TArray<TObjectPtr<UAbilityStateTransition>> Transitions;

	/** 仅在本状态停留期间挂在攻方身上的局部 GameplayEffect，离开本状态时自动移除。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|StateMachine")
	TArray<TSubclassOf<UGameplayEffect>> StateLocalEffects;

	/** 激活时是否要求攻方已存在活跃的 UInteractionSessionComponent（入口起手能力可设为 false）。 */
	bool bRequiresActiveSession = true;

private:
	void EnterStateTransitions(UInteractionSessionComponent* Session);
	void ExitStateTransitions(UInteractionSessionComponent* Session);
	void ApplyStateLocalEffects();
	void RemoveStateLocalEffects();
	void ExitCurrentStateInternal(bool bWasCancelled, bool bIsTransitioningOut);

	TWeakObjectPtr<UInteractionSessionComponent> ActiveSession;
	TArray<FActiveGameplayEffectHandle, TInlineAllocator<2>> ActiveLocalEffectHandles;
	bool bStateEntered = false;
	bool bStateExited = false;
	bool bIsTransitioning = false;
	bool bEndedBySession = false;
};

#undef UE_API
