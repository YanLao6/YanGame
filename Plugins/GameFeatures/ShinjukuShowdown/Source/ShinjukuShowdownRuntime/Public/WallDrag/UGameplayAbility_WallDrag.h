#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "Engine/TimerHandle.h"

#include "UGameplayAbility_WallDrag.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class APawn;
class UAbilitySystemComponent;
class UMoverComponent;
class UTargetingPreset;
class UWallDragConfigDataAsset;
class UWallDragSessionComponent;
struct FMoverAuxStateContext;
struct FMoverSyncState;
struct FTargetingRequestHandle;

/**
 * 按墙摩擦（WallDrag）输入触发能力（默认绑定 F 键）。
 *
 * 客户端按 F 键预测激活并上报本地 ChaosMover 物理帧戳（FThrowActivationTargetData）；
 * 服务端推进至同一物理帧后运行 DA_TargetingPreset_WallDrag 选人，
 * 命中后扣除消耗并交由 UWallDragSessionComponent 驱动全流程状态机。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_WallDrag : public UYanGameplayAbility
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

	/** 按墙摩擦核心参数与效果引用配置资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "WallDrag")
	TObjectPtr<UWallDragConfigDataAsset> WallDragConfig;

	/** 前方 90° 目标选取、过滤与排序管线预设资产。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "WallDrag")
	TObjectPtr<UTargetingPreset> TargetingPreset;

private:
	UFUNCTION()
	void OnMoverPostFinalizeForTargeting(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	void OnActivationTargetDataSet(const FGameplayAbilityTargetDataHandle& TargetDataHandle, FGameplayTag ApplicationTag, uint32 RequestSerial);
	void OnTargetingSyncTimeout(uint32 RequestSerial);
	void CancelPendingTargetingSync();
	void ExecuteWallDragTargeting(uint32 RequestSerial);
	void OnTargetingCompleted(FTargetingRequestHandle RequestHandle, uint32 RequestSerial);
	void OnSessionFinished(bool bWasAborted);
	void UnbindSessionDelegate();

	TWeakObjectPtr<UAbilitySystemComponent> PendingTargetDataAbilitySystem;
	TWeakObjectPtr<UMoverComponent> PendingFrameWaitMover;
	TWeakObjectPtr<UWallDragSessionComponent> ActiveSessionComponent;

	FDelegateHandle PendingTargetDataDelegateHandle;
	FDelegateHandle SessionFinishedDelegateHandle;
	FGameplayAbilitySpecHandle PendingTargetDataSpecHandle;
	FPredictionKey PendingTargetDataPredictionKey;

	FTimerHandle TargetDataWaitTimer;
	FTimerHandle FrameWaitTimer;
	int32 PendingTargetServerFrame = INDEX_NONE;
	uint32 PendingTargetingRequestSerial = 0;
	uint32 TargetingRequestSerial = 0;
};

#undef UE_API
