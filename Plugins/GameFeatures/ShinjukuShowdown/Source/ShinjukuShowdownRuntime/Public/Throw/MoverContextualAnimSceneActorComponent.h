#pragma once

#include "CoreMinimal.h"
#include "ContextualAnimSceneActorComponent.h"
#include "Engine/DataAsset.h"
#include "Engine/TimerHandle.h"
#include "MoverSimulationTypes.h"
#include "MoverMode/ContextualSceneMovement.h"

#include "MoverContextualAnimSceneActorComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UCapsuleComponent;
class UContextualAnimSceneAsset;
class UMoverComponent;

/** 单个 ContextualAnimSceneAsset 下按 Role 映射 Mover MovementMode 的二维配置条目。 */
USTRUCT(BlueprintType)
struct FContextualSceneRoleModeMap
{
	GENERATED_BODY()

	/** 该 CAS 下未在 RoleModeNames 中单独指定的角色使用的默认 MovementMode 名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ContextualAnim|Mover")
	FName DefaultModeName = UContextualSceneMovementMode::ModeName;

	/** 第二维映射：按 CAS 中的 Role（如 Attacker / Victim）指定对应的 MovementMode 名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ContextualAnim|Mover")
	TMap<FName, FName> RoleModeNames;

	FName GetModeNameForRole(const FName Role) const
	{
		if (const FName* Found = RoleModeNames.Find(Role); Found && !Found->IsNone())
		{
			return *Found;
		}
		return DefaultModeName;
	}
};

/** ContextualAnimSceneAsset 到 Mover MovementMode 的二维映射数据资产（(SceneAsset, Role) -> MovementModeName）。 */
UCLASS(MinimalAPI, BlueprintType)
class UMoverContextualSceneModeDataAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	/** 第一维映射：UContextualAnimSceneAsset -> (Role -> MovementModeName) 二维映射表。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ContextualAnim|Mover")
	TMap<TObjectPtr<const UContextualAnimSceneAsset>, FContextualSceneRoleModeMap> SceneMovementModes;

	/** 未在 SceneMovementModes 中配置的 CAS 所使用的兜底默认 MovementMode 名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ContextualAnim|Mover")
	FName DefaultSceneMovementModeName = UContextualSceneMovementMode::ModeName;

	/** 查询给定 CAS 与 Role 对应的 Mover MovementMode 名称。 */
	UE_API FName GetMovementModeNameForScene(const UContextualAnimSceneAsset* InSceneAsset, FName Role = NAME_None) const;
};

/**
 * 将双人 Contextual Animation（CAS）接入 ChaosMover：双方先在物理仿真中落位，再播放场景动画。
 * 对齐和播放期间使用专用胶囊碰撞设置，动画的 Root Motion 交由 Mover 驱动。
 */
UCLASS(MinimalAPI, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UMoverContextualAnimSceneActorComponent : public UContextualAnimSceneActorComponent
{
	GENERATED_BODY()

public:
	UE_API explicit UMoverContextualAnimSceneActorComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	//~Begin UActorComponent Interface
	UE_API virtual void InitializeComponent() override;
	UE_API virtual void UninitializeComponent() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

	/** 查询给定 CAS 与 Role 对应的 Mover MovementMode 名称。 */
	UE_API FName GetMovementModeNameForScene(const UContextualAnimSceneAsset* InSceneAsset = nullptr, FName Role = NAME_None) const;

	/** 是否可参加新的对齐场景，尚在等待 Mover 落位时也不能重复参加。 */
	UE_API bool CanStartAlignedScene(const UContextualAnimSceneAsset* InSceneAsset = nullptr, FName Role = NAME_None) const;

	/**
	 * 仅权威端可调用，且调用组件必须属于双人绑定的 Primary。
	 * 返回 true 表示双方对齐请求已入队，不代表 CAS 已开始播放；后续落位失败通过 OnAlignmentAborted 通知。
	 */
	UE_API bool StartAlignedScene(const FContextualAnimSceneBindings& InBindings);

	/** 在权威端取消尚未完成的落位，或让正在播放的双方退出场景。 */
	UE_API void CancelAlignedScene();

	/** 对齐阶段尚未进场即失败或超时中断时触发。 */
	FSimpleMulticastDelegate OnAlignmentAborted;

	/** CAS 到 Mover MovementMode 的二维映射数据资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ContextualAnim|Mover")
	TObjectPtr<const UMoverContextualSceneModeDataAsset> SceneModeData;

protected:
	//~Begin UContextualAnimSceneActorComponent Interface
	UE_API virtual void OnTickPose(class USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion) override;
	UE_API virtual void AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets) override;
	UE_API virtual void OnRep_Bindings() override;
	UE_API virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	UE_API virtual void SetCollisionState(const FContextualAnimSceneBinding& Binding) override;
	UE_API virtual void RestoreCollisionState(const FContextualAnimSceneBinding& Binding) override;
	//~End UContextualAnimSceneActorComponent Interface

private:
	UFUNCTION()
	void ApplyAlignmentPresentation(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	UFUNCTION()
	void OnRep_AlignedSceneCollision();

	void SetAlignedSceneCollision(bool bEnabled);
	bool ApplyAlignedSceneCollision();
	void RestoreAlignedSceneCollision();
	void SetupMoverRootMotionForCurrentBinding();
	void QueueMoverRootMotion(UMoverComponent& MoverComp, UAnimMontage& AnimMontage, float StartingMontagePosition);
	void CancelMoverRootMotion();
	bool ShouldQueueMoverRootMotion() const;
	// 权威端轮询双方仿真状态，确认同一场景已落位后才启动 CAS。
	void TryStartAlignedScene();
	// 客户端等双方的碰撞设置与本地仿真落位就绪后，才处理复制的 CAS 绑定。
	void TryPlayReplicatedScene();
	void ReleaseSceneMovement(uint32 SceneId);
	void ClearPendingAlignment(bool bRestoreCollision = true);

	// 仅发起方持有的待启动绑定；双方通过 AlignmentPartner 关联同一次对齐。
	UPROPERTY(Transient)
	FContextualAnimSceneBindings PendingSceneBindings;

	// 用于区分需要等待 Mover 落位的复制场景与普通 CAS；0 表示无匹配 ID。
	UPROPERTY(Transient, Replicated)
	uint8 ReplicatedAlignedSceneId = 0;

	// 权威端发布的专用碰撞开关；关闭后，本地仍可能等待 Mover 退出场景模式再恢复胶囊。
	UPROPERTY(Transient, ReplicatedUsing = OnRep_AlignedSceneCollision)
	bool bReplicatedAlignedSceneCollision = false;

	TWeakObjectPtr<UCapsuleComponent> AlignedSceneCapsule;
	FName PreviousCapsuleProfile;
	ECollisionChannel PreviousCapsuleObjectType = ECC_Pawn;
	ECollisionResponse PreviousCapsuleChannelResponse = ECR_Block;
	bool bUsesAlignedSceneCollision = false;

	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> AlignmentPartner;
	TWeakObjectPtr<UMoverComponent> SceneMover;
	FTimerHandle AlignmentTimer;
	double AlignmentDeadline = 0;
	uint32 PresentationSceneId = 0;
	bool bPresentationHasRootMotion = false;

	bool bHasQueuedMoverRootMotion = false;
	bool bAsyncSimDrivenMontageActive = false;
};

#undef UE_API
