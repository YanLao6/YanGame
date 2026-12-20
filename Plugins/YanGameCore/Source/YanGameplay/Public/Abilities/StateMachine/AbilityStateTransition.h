#pragma once

#include "Abilities/StateMachine/AbilityStateTypes.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"

#include "AbilityStateTransition.generated.h"

#define UE_API YANGAMEPLAY_API

class UAbilityStateBase;
class UInteractionSessionComponent;

/**
 * 能力状态机轻量转换器基类。
 * 参考 UBaseMovementModeTransition 设计，通过 EditInlineNew / DefaultToInstanced 内联配置于状态蓝图 Transitions[] 中，
 * 既支持逐帧轮询条件评估（Evaluate），也支持事件驱动主动发起切换（RequestTransition）。
 */
UCLASS(MinimalAPI, Abstract, BlueprintType, Blueprintable, EditInlineNew, DefaultToInstanced)
class UAbilityStateTransition : public UObject
{
	GENERATED_BODY()

public:
	/** 所属状态进入时调用，用于重置局部状态与绑定事件监听。 */
	UE_API virtual void OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session);

	/** 所属状态退出或取消时调用，用于解绑事件并清理临时引用。 */
	UE_API virtual void OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session);

	/** 每帧由状态基类驱动的转换评估；默认不触发切换。 */
	UE_API virtual FAbilityStateTransitionResult Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, float DeltaTime);

protected:
	/** 事件回调内主动请求所属状态向 NextStateTag 流转。 */
	UE_API bool RequestTransition(const FGameplayTag& NextStateTag, const FAbilityStateTransitionPayload& Payload = FAbilityStateTransitionPayload());

	/** 返回当前绑定的所属状态能力。 */
	UAbilityStateBase* GetOwnerState() const { return CachedOwnerState.Get(); }

	/** 返回当前绑定的交互会话组件。 */
	UInteractionSessionComponent* GetSession() const { return CachedSession.Get(); }

private:
	TWeakObjectPtr<UAbilityStateBase> CachedOwnerState;
	TWeakObjectPtr<UInteractionSessionComponent> CachedSession;
};

/** 通用状态超时转换器：在状态内累计经过 DurationSeconds 后流转至 NextStateTag。 */
UCLASS(MinimalAPI, EditInlineNew, DefaultToInstanced, meta = (DisplayName = "Timeout Transition"))
class UAbilityTransition_Timeout : public UAbilityStateTransition
{
	GENERATED_BODY()

public:
	/** 允许停留在本状态的最长时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition", meta = (ClampMin = "0.01", ForceUnits = "s"))
	float DurationSeconds = 1.8f;

	/** 超时后流转的目标状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag NextStateTag;

	/** 超时切换附带的原因标签（可选）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag ReasonTag;

	//~Begin UAbilityStateTransition Interface
	UE_API virtual void OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session) override;
	UE_API virtual void OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session) override;
	UE_API virtual FAbilityStateTransitionResult Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, float DeltaTime) override;
	//~End UAbilityStateTransition Interface

private:
	double EnterWorldTime = 0.0;
	double AccumulatedSeconds = 0.0;
};

/** 通用松键转换器：订阅会话松键通知，支持进入状态前已松键时首帧立即流转。 */
UCLASS(MinimalAPI, EditInlineNew, DefaultToInstanced, meta = (DisplayName = "Input Release Transition"))
class UAbilityTransition_InputRelease : public UAbilityStateTransition
{
	GENERATED_BODY()

public:
	/** 松键后流转的目标状态标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag NextStateTag;

	/** 松键切换附带的原因标签（可选）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	FGameplayTag ReasonTag;

	/** 进入本状态前若会话已记录松键，是否在首帧 Evaluate 立即流转。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition")
	bool bTriggerImmediatelyIfAlreadyReleased = true;

	//~Begin UAbilityStateTransition Interface
	UE_API virtual void OnStateEnter(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session) override;
	UE_API virtual void OnStateExit(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session) override;
	UE_API virtual FAbilityStateTransitionResult Evaluate(UAbilityStateBase* OwnerState, UInteractionSessionComponent* Session, float DeltaTime) override;
	//~End UAbilityStateTransition Interface

private:
	void HandleSessionInputReleased();

	FDelegateHandle InputReleasedDelegateHandle;
};

#undef UE_API
