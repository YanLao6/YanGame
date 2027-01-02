#pragma once

#include "Camera/GameplayCameraTypes.h"
#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "MoverSimulationTypes.h"
#include "PairedMovement/PairedMovementTypes.h"
#include "RollbackInteraction/RollbackInteractionTypes.h"

#include "RollbackInteractionComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UAnimInstance;
class UAnimMontage;
class UCameraStateComponent;
class UContextualAnimSceneAsset;
class UGameplayEffect;
class UMoverComponent;
class USkeletalMeshComponent;
class USkinnedMeshComponent;
struct FStreamableHandle;

/**
 * 单个交互槽位的完整配置：将纯值物理规则与只读表现资产（CAS 资产、蒙太奇、特写镜头、确认结算 GE）解耦组织。
 * CAS 资产仅用作只读数据表（提取蒙太奇与相对偏移），不走 ContextualAnimation 网络复制。
 */
USTRUCT(BlueprintType)
struct FRollbackInteractionActionConfig
{
	GENERATED_BODY()

	/** 物理与帧数据规则（会同步给物理线程，PT 零 UObject 访问）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction")
	FRollbackInteractionActionRule Rule;

	/**
	 * 只读基础 CAS 资产：
	 * - Throw 样式：自动提取 Primary/Secondary 蒙太奇作为 Throwing 阶段动画，并可选推导相对偏移与 ExecuteFrames；
	 * - PairedCarry 样式：作为常规推进阶段（Active）动画源并可选推导相对偏移。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Presentation")
	TObjectPtr<UContextualAnimSceneAsset> BaseSceneAsset = nullptr;

	/** 是否在初始化时从 BaseSceneAsset 首帧自动推导相对偏移与偏角。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Presentation")
	bool bDeriveOffsetFromBaseScene = true;

	/** Throw 样式下是否从 BaseSceneAsset 有效播完时长自动换算 ExecuteFrames（60Hz）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Presentation")
	bool bDeriveExecuteFramesFromBaseScene = true;

	/** PairedCarry 左墙推人只读 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Wall")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallSceneAsset = nullptr;

	/** PairedCarry 右墙推人只读 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Wall")
	TObjectPtr<UContextualAnimSceneAsset> RightWallSceneAsset = nullptr;

	/** PairedCarry 左墙终结只读 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallFinishSceneAsset = nullptr;

	/** PairedCarry 右墙终结只读 CAS 资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|WallFinish")
	TObjectPtr<UContextualAnimSceneAsset> RightWallFinishSceneAsset = nullptr;

	/** 按阶段显式覆盖的主导方/发起方蒙太奇（优先于 BaseSceneAsset 提取结果）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Presentation")
	TMap<ERollbackInteractionPhase, TObjectPtr<UAnimMontage>> LeaderPhaseMontages;

	/** 按阶段显式覆盖的跟随方/受投方蒙太奇（优先于 BaseSceneAsset 提取结果）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Presentation")
	TMap<ERollbackInteractionPhase, TObjectPtr<UAnimMontage>> FollowerPhaseMontages;

	/** 常规配对阶段（Throwing / PairedActive）的导演特写镜头配置；留空表示不切特写。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Camera")
	FPairedCameraShotConfig ActiveCameraShot;

	/** 贴墙终结阶段（PairedFinish）的导演特写镜头配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Camera")
	FPairedCameraShotConfig WallFinishCameraShot;

	/** 延迟到已进入配对阶段后至少经过多少物理帧再推入特写镜头（默认 2 帧，避免误预测瞬切镜头抖动）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Camera", meta = (ClampMin = "0", ClampMax = "30"))
	int32 CameraShotConfirmDelayFrames = 2;

	/** 仅在权威端确认水位到达后施加给目标的伤害/状态 GameplayEffect，留空表示无额外 GE。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Settlement")
	TSubclassOf<UGameplayEffect> ConfirmedTargetEffect;

	/** 权威端确认水位到达后播放的一次性 GameplayCue 标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Settlement", meta = (Categories = "GameplayCue"))
	FGameplayTag ConfirmedGameplayCueTag;
};

/**
 * 通用多人回滚交互核心组件（挂载于 Pawn，实现 IMoverInputProducerInterface）：
 * 1. 权威端分配并复制稳定的 uint32 CombatantId，支持任意人数动态选人；
 * 2. 接收本地按键按下/松开并每帧向 FMoverInputCmdContext 写入极简 FRollbackInteractionInputs（零 RPC）；
 * 3. 消费 ChaosMover 最终化后的 FRollbackInteractionSyncState 与 FPairedMovementSyncState，
 *    驱动完全无状态的按帧动画定位（禁用动画 RootMotion + 置满权重 + 禁用 LegIK）、3D 视觉倾角与导演特写镜头；
 * 4. 在权威端按不可回滚确认水位幂等提交伤害/状态 GE 与 GameplayCue。
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class URollbackInteractionComponent : public UActorComponent, public IMoverInputProducerInterface
{
	GENERATED_BODY()

public:
	UE_API explicit URollbackInteractionComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 本 Pawn 支持的所有回滚交互动作槽位（最多 4 个，索引即 ActionSlot）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction")
	TArray<FRollbackInteractionActionConfig> ActionConfigs;

	/** 交互动画播放期间强制置 1 的腿部 IK 关闭曲线名。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|RollbackInteraction|Presentation")
	FName DisableLegIKCurveName = TEXT("DisableLegIK");

	/** 协同推进期间骨骼网格体 3D 视觉倾角平滑插值速率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|RollbackInteraction|Presentation", meta = (ClampMin = "0.5", ClampMax = "60"))
	float VisualTiltInterpSpeed = 8.0f;

	/** 退出协同推进后骨骼网格体回正插值速率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|RollbackInteraction|Presentation", meta = (ClampMin = "0.5", ClampMax = "60"))
	float VisualTiltRecoveryInterpSpeed = 10.0f;

	/** 平地斜坡推进允许的最大视觉俯仰角（度）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|RollbackInteraction|Presentation", meta = (ClampMin = "0", ClampMax = "45", ForceUnits = "degrees"))
	float MaxGroundSlopeVisualPitchDegrees = 25.0f;

	/** 权威端在消费输出时是否自动按当前服务器帧（减去延迟宽限）提交已完成结算事件。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Settlement")
	bool bAutoCommitConfirmedOnAuthority = true;

	/** 权威端自动提交的额外帧延迟（Server 自身不回滚，默认 0 即可立即确认）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|RollbackInteraction|Settlement", meta = (ClampMin = "0", ClampMax = "60"))
	int32 AuthorityConfirmDelayFrames = 0;

	/** 服务端分配并复制至全客户端的稳定战斗角色编号（0 表示尚未初始化）。 */
	UPROPERTY(Replicated, Transient)
	uint32 CombatantId = 0;

	/** 最新消费到的交互同步状态（包含回滚纠正后的最终态）。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Yan|RollbackInteraction")
	FRollbackInteractionSyncState InteractionState;

	/** 最新消费到的协同移动同步状态（用于贴墙/终结表现与镜头解析）。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Yan|RollbackInteraction")
	FPairedMovementSyncState PairedState;

	/** 最新消费到的物理仿真帧号。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Yan|RollbackInteraction")
	int32 LastSimulationFrame = INDEX_NONE;

	/** 本地输入入口：按下指定交互槽位（推进 PressSequence 并置位 HoldMask，不发送任何 RPC）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|RollbackInteraction")
	UE_API void RequestActionPress(uint8 ActionSlot);

	/** 本地输入入口：松开指定交互槽位（清除 HoldMask 对应位，不发送任何 RPC）。 */
	UFUNCTION(BlueprintCallable, Category = "Yan|RollbackInteraction")
	UE_API void RequestActionRelease(uint8 ActionSlot);

	/** 手动向输入命令包写入当前回滚交互输入（供 IMoverInputProducerInterface 与单元测试复用）。 */
	UE_API void WriteInteractionInput(FMoverInputCmdContext& InputCmd) const;

	/** 构建全部槽位的已解析纯值规则表（在 GT 预推导 CAS 偏移与时长，零 PT UObject 访问）。 */
	UE_API TArray<FRollbackInteractionActionRule, TInlineAllocator<FRollbackInteractionLocalSimInput::MaxActionSlots>> BuildResolvedActionRules() const;

	/** 由后端在游戏线程 FinalizeFrame 调用，更新最新（插值后）状态、无状态动画/镜头表现与权威结算。 */
	UE_API void ConsumeRollbackOutput(
		const FMoverTimeStep& TimeStep,
		const FMoverSyncState& SyncState,
		double SubFrameOffsetMs = 0.0);

	/** 查询在 ConfirmedThroughFrame 水位及以前尚未提交的指定完成事件。 */
	UE_API const FRollbackInteractionCompletion* FindPendingCompletion(
		uint32 Sequence,
		uint32 TargetCombatantId,
		int32 ConfirmedThroughFrame) const;

	/** 权威端在 ConfirmedThroughFrame 水位确认后幂等提交所有待结算完成事件；返回本次新提交数量。 */
	UE_API int32 CommitConfirmedCompletions(int32 ConfirmedThroughFrame);

	/** 权威端按明确事件序号与目标提交单条确认结算（便于外部对局管理器或单测精确驱动）。 */
	UE_API bool CommitConfirmedCompletion(AActor* TargetActor, uint32 Sequence, uint8 ActionSlot, int32 ConfirmedThroughFrame);

	/** 从指定只读 CAS 资产提取 Primary（Leader）或 Secondary（Follower）轨道的 UAnimMontage。 */
	static UE_API UAnimMontage* ExtractMontageFromSceneAsset(const UContextualAnimSceneAsset* SceneAsset, bool bFollowerRole);

	/**
	 * 从只读 CAS 资产烘焙双人确定性根运动轨迹（相对发起方 t=0 局部坐标架：X前、Y右、Z上）。
	 * 返回不可变共享对象，可供物理线程零 UObject 无锁采样。
	 */
	static UE_API TSharedPtr<const FRollbackInteractionTrajectory> BakeTrajectoryFromSceneAsset(
		const UContextualAnimSceneAsset& SceneAsset,
		const FTransform& MeshToActor,
		float SampleRateHz = 60.0f);

	/** 返回当前是否持有活跃导演特写镜头句柄。 */
	bool HasActiveCameraShot() const { return ActiveCameraShotHandle.IsValid(); }

	/** 按世界与 CombatantId 查找对应 Actor（仅游戏线程）。 */
	static UE_API AActor* FindActorByCombatantId_GameThread(const UWorld* World, uint32 InCombatantId);

	//~Begin IMoverInputProducerInterface
	UE_API virtual void ProduceInput_Implementation(int32 SimTimeMs, FMoverInputCmdContext& InputCmdResult) override;
	//~End IMoverInputProducerInterface

	//~Begin UActorComponent Interface
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UActorComponent Interface

private:
	friend class FRollbackInteractionSettlementTest;

	void RegisterCombatantComponent_GameThread();
	void UnregisterCombatantComponent_GameThread();
	void PreloadActionSceneAnimations();
	void ReleasePreloadedAnimations();

	UAnimMontage* ResolvePresentationMontage(bool& bOutLoop, bool& bOutHoldEndPose) const;
	void UpdatePresentation(const FMoverTimeStep& TimeStep, double SubFrameOffsetMs);
	void StopPresentation();
	void BindTickPoseIfNeeded(USkeletalMeshComponent* MeshComp);
	void UnbindTickPose();
	void OnOwnerMeshTickPose(USkinnedMeshComponent* SkinnedMeshComponent, float DeltaTime, bool bNeedsValidRootMotion);
	void ApplyLegIKSuppression(USkeletalMeshComponent* MeshComp, UAnimInstance* MainAnim) const;

	void UpdateCameraShot(const FMoverTimeStep& TimeStep);
	void PopCameraShot();

	void CaptureBaseMeshTransformIfNeeded(USkeletalMeshComponent* MeshComp);
	void UpdateVisualMeshTilt(float DeltaTime);
	void RestoreBaseMeshTransformImmediate();
	FQuat ComputeTargetVisualTiltQuat() const;

	TSharedPtr<const FRollbackInteractionTrajectory> GetOrBakeSceneTrajectory(const UContextualAnimSceneAsset* SceneAsset) const;
	bool ResolveBaseMeshToActorTransform(FTransform& OutMeshToActor) const;

	uint32 PressSequence = 0;
	uint8 LastPressedActionSlot = 0;
	uint8 HoldMask = 0;

	mutable TMap<TWeakObjectPtr<const UContextualAnimSceneAsset>, TSharedPtr<const FRollbackInteractionTrajectory>> CachedTrajectories;
	mutable bool bCachedTrajectoriesWithMesh = false;

	TSet<uint32> CommittedSequences;
	TSharedPtr<FStreamableHandle> PreloadHandle;

	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> PlayingMontage = nullptr;

	UPROPERTY(Transient)
	TWeakObjectPtr<UAnimInstance> PlayingAnimInstance;

	TWeakObjectPtr<USkeletalMeshComponent> TickPoseBoundMesh;
	float LastPresentedMontagePos = -1.0f;

	TWeakObjectPtr<USkeletalMeshComponent> TiltedMeshComponent;
	FVector BaseMeshRelativeLocation = FVector::ZeroVector;
	FQuat BaseMeshRelativeQuat = FQuat::Identity;
	FQuat CurrentVisualTiltQuat = FQuat::Identity;
	bool bHasCapturedBaseMeshTransform = false;

	TWeakObjectPtr<UCameraStateComponent> ActiveCameraStateComp;
	FCameraShotHandle ActiveCameraShotHandle;
	FGameplayTag ActiveCameraShotTag;
	float ActiveCameraShotScalar = 0.0f;
};

#undef UE_API
