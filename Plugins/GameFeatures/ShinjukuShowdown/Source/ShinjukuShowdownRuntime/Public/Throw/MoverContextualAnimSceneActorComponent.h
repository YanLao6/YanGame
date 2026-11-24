#pragma once

#include "CoreMinimal.h"
#include "ContextualAnimSceneActorComponent.h"
#include "Engine/TimerHandle.h"
#include "MoverSimulationTypes.h"
#include "MoverMode/ContextualSceneMovement.h"

#include "MoverContextualAnimSceneActorComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UMoverComponent;
/** 在 ChaosMover 中对齐双人位姿，并用 CAS Root Motion 驱动场景运动。 */
UCLASS(MinimalAPI, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UMoverContextualAnimSceneActorComponent : public UContextualAnimSceneActorComponent, public IMoverInputProducerInterface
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

	//~Begin IMoverInputProducerInterface
	UE_API virtual void ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult) override;
	//~End IMoverInputProducerInterface

	/** 是否可参加新的对齐场景，尚在等待 Mover 落位时也不能重复参加。 */
	UE_API bool CanStartAlignedScene() const;

	/** 本地主控端预测自身落位，权威端确认双人落位后启动场景。 */
	UE_API bool StartAlignedScene(const FContextualAnimSceneBindings& InBindings);

	/** 同步技能侧开启/关闭的双人碰撞忽略至非主控远端客户端（如被投者客户端）。 */
	UE_API void SetCollisionIgnoredActor(AActor* OtherActor);

	/** 对齐阶段尚未进场即失败或超时中断时触发。 */
	FSimpleMulticastDelegate OnAlignmentAborted;

protected:
	//~Begin UContextualAnimSceneActorComponent Interface
	UE_API virtual void PlayAnimation_Internal(UAnimSequenceBase* Animation, float StartTime, bool bSyncPlaybackTime) override;
	UE_API virtual void AddOrUpdateWarpTargets(int32 SectionIdx, int32 AnimSetIdx, const TArray<FContextualAnimWarpPoint>& WarpPoints, const TArray<FContextualAnimWarpTarget>& ExternalWarpTargets) override;
	UE_API virtual void OnRep_Bindings() override;
	UE_API virtual void OnLeaveScene(const FContextualAnimSceneBinding& Binding) override;
	//~End UContextualAnimSceneActorComponent Interface

private:
	UFUNCTION()
	void ApplyAlignmentPresentation(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	UFUNCTION()
	void OnRep_CollisionIgnoredActor();

	UFUNCTION()
	void OnCollisionIgnoredActorEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason);

	void ApplyCollisionIgnoredActor(AActor* NewTarget);
	void QueueMoverRootMotion(UMoverComponent& MoverComp, UAnimMontage& AnimMontage, float StartingMontagePosition);
	void CancelMoverRootMotion();
	bool ShouldQueueMoverRootMotion() const;
	void TryStartAlignedScene();
	void TryPlayReplicatedScene();
	void ReleaseSceneMovement(uint32 SceneId);
	void ClearPendingAlignment();

	UPROPERTY(Transient)
	FContextualAnimSceneBindings PendingSceneBindings;

	UPROPERTY(Transient, Replicated)
	uint8 ReplicatedAlignedSceneId = 0;

	UPROPERTY(Transient, ReplicatedUsing = OnRep_CollisionIgnoredActor)
	TObjectPtr<AActor> ReplicatedCollisionIgnoredActor = nullptr;

	TWeakObjectPtr<AActor> ActiveCollisionIgnoredActor;
	bool bHasActiveCollisionIgnore = false;

	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> AlignmentPartner;
	TWeakObjectPtr<UMoverComponent> SceneMover;
	FContextualScenePrediction PendingPrediction;
	uint32 PredictionSerial = 0;
	FTimerHandle AlignmentTimer;
	double AlignmentDeadline = 0;
	uint32 PresentationSceneId = 0;
	bool bPresentationHasRootMotion = false;

	bool bHasQueuedMoverRootMotion = false;
};

#undef UE_API
