#pragma once

#include "CoreMinimal.h"
#include "ContextualAnimSceneActorComponent.h"
#include "Engine/DataAsset.h"
#include "Engine/TimerHandle.h"
#include "MoverSimulationTypes.h"
#include "MoverMode/ContextualSceneMovement.h"

#include "MoverContextualAnimSceneActorComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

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
 * 单 Actor 粒度的 Contextual Animation（CAS）与 ChaosMover 适配组件：
 * 负责向异步 Mover 提交单人落位与 SimDriven RootMotion、抑制 CAS 自身的 MontageSync，
 * 以及在客户端等待参与方物理落位后再播放复制的场景绑定。碰撞行为复用 CAS 资产原生的 CollisionBehaviors。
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

	/** 当前 Actor 是否可进入新的预对齐场景（不含跨 Actor 检查）。 */
	UE_API bool CanEnterAlignedScene(const UContextualAnimSceneAsset* InSceneAsset = nullptr, FName Role = NAME_None) const;

	/** 权威端为当前 Actor 提交单人场景落位请求。 */
	UE_API bool BeginAlignedScenePreparation(uint32 SceneId, FName ModeName, const FTransform& TargetTransform, float DurationSeconds, float SchedulingDelaySeconds);

	/** 权威端取消当前 Actor 尚未进场的落位请求并释放场景移动模式。 */
	UE_API void CancelAlignedScenePreparation(uint32 SceneId);

	/** 当前 Actor 的 Mover 仿真状态是否已确认落位到指定 SceneId。 */
	UE_API bool IsAlignedForScene(uint32 SceneId) const;

	/** 权威端在所有参与方完成落位后启动 CAS，并记录 ReplicatedAlignedSceneId 供客户端门控。 */
	UE_API bool StartPreparedContextualAnimScene(const FContextualAnimSceneBindings& InBindings);

	/** CAS 到 Mover MovementMode 的二维映射数据资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ContextualAnim|Mover")
	TObjectPtr<const UMoverContextualSceneModeDataAsset> SceneModeData;

protected:
	//~Begin UContextualAnimSceneActorComponent Interface
	UE_API virtual void OnTickPose(class USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion) override;
	UE_API virtual void AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets) override;
	UE_API virtual void OnRep_Bindings() override;
	UE_API virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	//~End UContextualAnimSceneActorComponent Interface

private:
	// 仿真离开场景模式后，恢复仍停在零播放速率的异步蒙太奇。
	UFUNCTION()
	void OnMoverPostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	// 客户端等待所有参与方的本地仿真落位就绪后，再处理复制的 CAS 绑定。
	void TryPlayReplicatedScene();
	void SetupMoverRootMotionForCurrentBinding();
	void CancelMoverRootMotion();
	void ReleaseSceneMovement(uint32 SceneId);

	// 用于区分需要等待 Mover 落位的复制场景与普通 CAS；0 表示无匹配 ID。
	UPROPERTY(Transient, Replicated)
	uint8 ReplicatedAlignedSceneId = 0;

	TWeakObjectPtr<UMoverComponent> SceneMover;
	FTimerHandle                    ReplicatedSceneWaitTimer;
	double                          ReplicatedSceneDeadline = 0.0;
	uint32                          PendingAlignmentSceneId = 0;
	bool                            bHasQueuedMoverRootMotion = false;
	bool                            bAsyncSimDrivenMontageActive = false;
};

#undef UE_API
