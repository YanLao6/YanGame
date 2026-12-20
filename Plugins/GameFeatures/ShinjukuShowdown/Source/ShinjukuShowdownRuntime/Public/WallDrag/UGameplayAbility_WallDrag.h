#pragma once

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "Engine/TimerHandle.h"

#include "UGameplayAbility_WallDrag.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;
class UAbilitySystemComponent;
class UGameplayEffect;
class UMoverComponent;
class UTargetingPreset;
struct FMoverAuxStateContext;
struct FMoverSyncState;
struct FTargetingRequestHandle;

/**
 * 按墙摩擦（WallDrag）起手入口状态能力（默认绑定 F 键，蓝图资产 GA_WallDrag_Start）。
 *
 * 客户端按 F 键本地预测激活并上报 ChaosMover 物理帧戳（FThrowActivationTargetData）；
 * 服务端对齐物理帧后运行 90°/5m 选人预设（UTargetingPreset），命中后 CommitAbility、
 * 初始化 UInteractionSessionComponent 共享资源并无空窗流转至 Carry 状态；未命中直接结束且不进冷却。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_WallDrag : public UAbilityStateBase
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_WallDrag(const FObjectInitializer& ObjectInitializer);

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	//~Begin UGameplayAbility Interface
	UE_API virtual bool CanActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayTagContainer* SourceTags = nullptr, const FGameplayTagContainer* TargetTags = nullptr, FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	//~End UGameplayAbility Interface

	/** 前方 90°/5m 目标选取、过滤与排序管线预设资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Start")
	TObjectPtr<UTargetingPreset> TargetingPreset;

	/** 命中目标后流转进入的抓持飞行状态标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Start")
	FGameplayTag CarryStateTag;

	/** 跨状态零空窗追踪松键的输入标签（默认 InputTag.ShinjukuShowdown.WallDrag）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Start")
	FGameplayTag ReleaseTrackingInputTag;

	/** 会话期间挂在攻方上的共享活跃效果（留空时由会话维护 Status.ShinjukuShowdown.WallDrag.Active）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|SessionEffects")
	TSubclassOf<UGameplayEffect> AttackerActiveEffect;

	/** 抓取与摩擦期间挂在守方上的被抓互斥效果（跨阶段保持零空窗）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|SessionEffects")
	TSubclassOf<UGameplayEffect> VictimGrabbedEffect;

	/** 抓取初期挂在守方上的短暂眩晕效果（结束后守方可使用挣脱）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|SessionEffects")
	TSubclassOf<UGameplayEffect> VictimStunEffect;

	/** 攻方是否保持自身偏好视角；关闭时攻方强制切为第三人称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Camera")
	bool bAttackerKeepPreferredPerspective = true;

	/** 被抓守方在会话期间是否强制切为第三人称以防眩晕。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Camera")
	bool bVictimForceThirdPerson = true;

	/** 会话视角覆写栈优先级。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Camera")
	int32 CameraPerspectiveOverridePriority = 50;

private:
	UFUNCTION()
	void OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	void OnActivationTargetDataSet(const FGameplayAbilityTargetDataHandle& TargetDataHandle, FGameplayTag ApplicationTag, uint32 RequestSerial);
	void OnTargetingSyncTimeout(uint32 RequestSerial);
	void CancelPendingTargetingSync();
	void ExecuteWallDragTargeting(uint32 RequestSerial);
	void OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);

	TWeakObjectPtr<UAbilitySystemComponent> PendingTargetDataAbilitySystem;
	TWeakObjectPtr<UMoverComponent> PendingFrameWaitMover;

	FDelegateHandle PendingTargetDataDelegateHandle;
	FGameplayAbilitySpecHandle PendingTargetDataSpecHandle;
	FPredictionKey PendingTargetDataPredictionKey;

	FTimerHandle TargetDataWaitTimer;
	FTimerHandle FrameWaitTimer;
	int32 PendingTargetServerFrame = INDEX_NONE;
	uint32 PendingTargetingRequestSerial = 0;
	uint32 TargetingRequestSerial = 0;
};

#undef UE_API
