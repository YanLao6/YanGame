#pragma once

#include "Abilities/StateMachine/AbilityStateTypes.h"
#include "ActiveGameplayEffectHandle.h"
#include "Camera/GameplayCameraTypes.h"
#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

#include "InteractionSessionComponent.generated.h"

#define UE_API YANGAMEPLAY_API

class AActor;
class APawn;
class UAbilityStateBase;
class UAbilitySystemComponent;
class UCameraStateComponent;
class UGameplayEffect;
class UYanHealthComponent;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnInteractionSessionFinished, bool /*bWasAborted*/);
DECLARE_MULTICAST_DELEGATE(FOnInteractionSessionInputReleased);

/**
 * 通用多阶段双人交互会话组件。
 *
 * 挂载在攻方 Pawn 上（支持蓝图预挂载及 FindOrCreate 兼容），跨多个子状态 Ability 持久维护：
 * 1. 共享会话上下文（SessionId、Victim、ActiveStateTag、TrackedReleaseInputTag）并网络复制；
 * 2. 共享状态与安全兜底（双方共享控制/活跃 GE 与标签，监听死亡/EndPlay/攻方被打断并幂等 AbortSession）；
 * 3. 共享视角覆写与攻守同步特写运镜（支持同会话内特写平滑替换与成对回收，以及统一震屏/GameplayCue 分发）；
 * 4. 跨状态可靠松键同步（客户端监测 IsInputTagActive 并经 Reliable Server RPC 上报服务端）；
 * 5. 状态切换载荷交接与当前活跃状态的统一 Tick 驱动。
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Gameplay), meta = (BlueprintSpawnableComponent))
class UInteractionSessionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API explicit UInteractionSessionComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 在指定 Actor 上查找已存在的会话组件，不创建。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine", meta = (DefaultToSelf = "Owner"))
	static UE_API UInteractionSessionComponent* Find(const AActor* Owner);

	/** 在指定 Actor 上查找或按需创建并注册会话组件。 */
	static UE_API UInteractionSessionComponent* FindOrCreate(AActor* Owner);

	/** 服务端初始化并开启一次新的交互会话。 */
	UE_API bool BeginSession(const FInteractionSessionInitParams& Params);

	/** 服务端结束当前交互会话并幂等清理全部共享资源与活跃状态。 */
	UE_API void FinishSession(bool bWasAborted = false, const TCHAR* Reason = TEXT("Completed"));

	/** 服务端异常中止当前交互会话并通知当前状态执行中止清理。 */
	UE_API void AbortSession(const TCHAR* Reason = TEXT("ExternalCancel"));

	/** 返回当前会话是否处于活跃状态。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	bool IsSessionActive() const { return bSessionActive; }

	/** 返回当前复制的会话编号（0 表示无活跃会话）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	int32 GetSessionId() const { return SessionId; }

	/** 返回当前交互目标 Actor。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	AActor* GetVictim() const { return Victim.Get(); }

	/** 返回当前交互目标 Pawn（若非 Pawn 则返回 nullptr）。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	UE_API APawn* GetVictimPawn() const;

	/** 返回当前活跃的状态标签。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	FGameplayTag GetActiveStateTag() const { return ActiveStateTag; }

	/** 返回当前注册的活跃状态能力实例。 */
	UAbilityStateBase* GetActiveState() const { return ActiveState.Get(); }

	/** 返回当前会话跨状态监测的输入标签。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	FGameplayTag GetTrackedReleaseInputTag() const { return TrackedReleaseInputTag; }

	/** 当前会话是否已经收到松键信号。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	bool HasInputBeenReleased() const { return bInputReleased; }

	/** 服务端直接记录松键并广播 OnSessionInputReleased（同时供 RPC 与自动化测试调用）。 */
	UE_API void NotifyInputReleased();

	/** 状态能力激活时向会话登记自身为当前活跃状态。 */
	UE_API void RegisterActiveState(UAbilityStateBase* State);

	/** 状态能力退出时从会话注销自身。 */
	UE_API void UnregisterActiveState(UAbilityStateBase* State);

	/** 标记是否正处于状态切换交接中，避免切换瞬间的空窗误判。 */
	UE_API void MarkTransitionPending(bool bPending);

	/** 写入待由下一状态消费的强类型切换载荷。 */
	UE_API void SetPendingTransitionPayload(const FGameplayTag& TargetStateTag, const FAbilityStateTransitionPayload& Payload);

	/** 取出并清空匹配指定状态标签的切换载荷。 */
	UE_API bool ConsumePendingTransitionPayload(const FGameplayTag& StateTag, FAbilityStateTransitionPayload& OutPayload);

	/** 提前移除守方上的全部会话级控制效果与被抓标签（如甩飞释放瞬间解除控制）。 */
	UE_API void RemoveVictimControlEffects();

	/** 提前移除会话初始施加给守方的眩晕效果，保留被抓互斥状态。 */
	UE_API void RemoveVictimStunEffect();

	/** 查询会话初始施加给守方的眩晕效果是否仍处于生效中。 */
	UE_API bool IsVictimStillStunned() const;

	/** 向守方施加一个 GameplayEffect，可选纳入会话控制效果句柄追踪。 */
	UE_API FActiveGameplayEffectHandle ApplyEffectToVictim(TSubclassOf<UGameplayEffect> EffectClass, bool bTrackAsVictimControl = false, const UObject* SourceObject = nullptr);

	/** 向攻方施加一个 GameplayEffect，可选纳入会话攻方效果句柄追踪。 */
	UE_API FActiveGameplayEffectHandle ApplyEffectToAttacker(TSubclassOf<UGameplayEffect> EffectClass, bool bTrackAsAttackerOwned = false, const UObject* SourceObject = nullptr);

	/**
	 * 推送会话级特写运镜：攻守双方互相设为 FocusTarget，支持在同一会话内由特写 1 平滑替换为特写 2 并成对回收。
	 */
	UFUNCTION(BlueprintCallable, Category = "Yan|StateMachine")
	UE_API bool PushSessionCameraShot(FGameplayTag ShotTag, int32 PriorityOverride = -1, float ScalarParam = 0.0f, bool bApplyToVictim = true);

	/** 回收当前活跃的会话级特写运镜（攻守成对回收，幂等）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|StateMachine")
	UE_API void PopSessionCameraShot();

	/** 当前是否存在尚未回收的会话级特写运镜句柄。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	bool HasActiveSessionCameraShot() const { return AttackerShotHandle.IsValid() || VictimShotHandle.IsValid(); }

	/** 返回当前活跃的会话级特写运镜标签。 */
	UFUNCTION(BlueprintPure, Category = "Yan|StateMachine")
	FGameplayTag GetActiveSessionCameraShotTag() const { return ActiveCameraShotTag; }

	/** 在攻守双方镜头状态组件上触发目录震屏。 */
	UE_API void PlayCameraShakeOnParticipants(const FGameplayTag& ShakeTag, float Scale = 1.0f) const;

	/** 通过攻方 ASC 在指定位置与法线处触发瞬时 GameplayCue。 */
	UE_API void TriggerGameplayCue(const FGameplayTag& CueTag, const FVector& Location, const FVector& Normal) const;

	/** 会话自然结束或异常中止时广播，每次会话保证至多广播一次。 */
	FOnInteractionSessionFinished OnSessionFinished;

	/** 会话监测到松键时在权威端广播。 */
	FOnInteractionSessionInputReleased OnSessionInputReleased;

	//~Begin UActorComponent Interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End UActorComponent Interface

protected:
	/** 客户端零空窗监测到 TrackedReleaseInputTag 松开后可靠上报服务端。 */
	UFUNCTION(Server, Reliable)
	UE_API void ServerNotifyInputReleased(int32 InSessionId);

private:
	UFUNCTION()
	void OnRep_SessionId();

	UFUNCTION()
	void OnRep_TrackedReleaseInputTag();

	UFUNCTION()
	void OnParticipantEndPlay(AActor* Actor, EEndPlayReason::Type Reason);

	UFUNCTION()
	void OnParticipantDeathStarted(AActor* OwningActor);

	void OnAttackerInterruptTagChanged(FGameplayTag Tag, int32 NewCount);

	void BindSafetyListeners(AActor& Attacker, AActor& InVictim, const FGameplayTagContainer& InterruptTags);
	void UnbindSafetyListeners();
	void ApplySharedStartEffects(const FInteractionSessionInitParams& Params);
	void RemoveAllOwnedEffectsAndTags();
	void ApplyCameraPerspectiveOverrides(AActor& Attacker, AActor& InVictim, const FInteractionSessionInitParams& Params);
	void ClearCameraPerspectiveOverrides();
	void PollLocalInputRelease();
	void UpdateComponentTickState();
	void CleanupSessionInternal(bool bWasAborted, const TCHAR* Reason);

	/** 复制的会话编号（0 表示未激活）。 */
	UPROPERTY(Transient, ReplicatedUsing = OnRep_SessionId, BlueprintReadOnly, Category = "Yan|StateMachine", meta = (AllowPrivateAccess = "true"))
	int32 SessionId = 0;

	/** 复制的交互目标 Actor。 */
	UPROPERTY(Transient, Replicated, BlueprintReadOnly, Category = "Yan|StateMachine", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<AActor> Victim;

	/** 复制的当前活跃状态标签。 */
	UPROPERTY(Transient, Replicated, BlueprintReadOnly, Category = "Yan|StateMachine", meta = (AllowPrivateAccess = "true"))
	FGameplayTag ActiveStateTag;

	/** 复制的松键监测输入标签。 */
	UPROPERTY(Transient, ReplicatedUsing = OnRep_TrackedReleaseInputTag, BlueprintReadOnly, Category = "Yan|StateMachine", meta = (AllowPrivateAccess = "true"))
	FGameplayTag TrackedReleaseInputTag;

	TWeakObjectPtr<UAbilityStateBase> ActiveState;
	TWeakObjectPtr<UAbilitySystemComponent> AttackerASC;
	TWeakObjectPtr<UAbilitySystemComponent> VictimASC;
	TWeakObjectPtr<UYanHealthComponent> BoundAttackerHealth;
	TWeakObjectPtr<UYanHealthComponent> BoundVictimHealth;

	TWeakObjectPtr<UCameraStateComponent> AttackerPerspectiveCameraComp;
	TWeakObjectPtr<UCameraStateComponent> VictimPerspectiveCameraComp;
	FCameraShotHandle AttackerPerspectiveHandle;
	FCameraShotHandle VictimPerspectiveHandle;

	TWeakObjectPtr<UCameraStateComponent> AttackerShotCameraComp;
	TWeakObjectPtr<UCameraStateComponent> VictimShotCameraComp;
	FCameraShotHandle AttackerShotHandle;
	FCameraShotHandle VictimShotHandle;
	FGameplayTag ActiveCameraShotTag;

	TArray<TPair<FGameplayTag, FDelegateHandle>> AttackerInterruptTagHandles;
	TArray<FActiveGameplayEffectHandle, TInlineAllocator<4>> VictimControlEffectHandles;
	TArray<FActiveGameplayEffectHandle, TInlineAllocator<2>> AttackerOwnedEffectHandles;
	FActiveGameplayEffectHandle VictimStunEffectHandle;
	FGameplayTag OwnedLooseAttackerActiveTag;
	FGameplayTag OwnedLooseVictimGrabbedTag;

	FGameplayTag PendingTransitionTargetTag;
	FAbilityStateTransitionPayload PendingTransitionPayload;
	bool bHasPendingTransitionPayload = false;

	bool bSessionActive = false;
	bool bIsCleaningUp = false;
	bool bIsTransitionPending = false;
	bool bInputReleased = false;
	int32 LocalReportedReleaseSessionId = 0;
};

#undef UE_API
