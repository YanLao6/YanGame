#pragma once

#include "Abilities/StateMachine/AbilityStateBase.h"
#include "Chaos/ChaosEngineInterface.h"
#include "MoverMode/WallDrag/WallDragSurfaceTypes.h"
#include "MoverMode/WallGrind/WallGrindAuthorityComponent.h"
#include "WallDrag/States/WallDragStateTypes.h"

#include "GameplayAbility_WallDragSurfaceDrag.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UContextualAnimSceneAsset;
class UGameplayEffect;
class UMoverComponent;
class UMoverContextualAnimSceneActorComponent;

/**
 * 按面摩擦状态能力共用基类（分别配置为 GA_WallDrag_WallDrag 与 GA_WallDrag_GroundDrag）。
 *
 * 负责启动 UWallGrindAuthorityComponent 3D 表面折线推进、在同服务器物理帧衔接结束抓持飞行并保留配对胶囊禁用、
 * 根据 WallSide 自动选取左右墙镜像 CAS_WallDrag_DragLoop（不推入特写镜头）、
 * 以及步进结算伤害/负荷、Chaos 局部定向断裂、材质区分 GameplayCue 与震屏。
 */
UCLASS(MinimalAPI, Blueprintable)
class UGameplayAbility_WallDragSurfaceDrag : public UAbilityStateBase
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_WallDragSurfaceDrag(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 按表面类型与左右墙方位解析应播放的摩擦循环 CAS 资产（左右任一侧留空自动回退另一侧）。 */
	UE_API UContextualAnimSceneAsset* ResolveDragLoopSceneAsset(ESurfaceDragType SurfaceType, EWallDragWallSide WallSide) const;

	/** 按命中的物理表面类型解析对应的摩擦步进 GameplayCue 标签。 */
	UE_API FGameplayTag ResolveScrapeCueTag(EPhysicalSurface SurfaceType) const;

	/** 按左右墙方位解析攻守各自相对路径切线的水平偏角（度）。 */
	UE_API void ResolveYawOffsetsForWallSide(EWallDragWallSide WallSide, float& OutAttackerYawOffset, float& OutVictimYawOffset) const;

	/** 返回当前活跃贴面推进会话编号。 */
	uint64 GetActiveWallGrindSessionId() const { return ActiveWallGrindSessionId; }

	/** 返回当前贴面推进组件。 */
	UWallGrindAuthorityComponent* GetWallGrindComponent() const { return BoundWallGrindComp.Get(); }

	/** 返回当前摩擦对应的左右墙方位。 */
	EWallDragWallSide GetActiveWallSide() const { return ActiveWallSide; }

	/** 返回当前摩擦对应的表面类型。 */
	ESurfaceDragType GetActiveSurfaceType() const { return ActiveSurfaceType; }

	/** 返回跨阶段保持的配对胶囊禁用会话编号。 */
	uint64 GetPairContactSessionId() const { return ActivePairContactSessionId; }

	/** 当前会话是否已完成过一次斜墙转贴地。 */
	bool HasTransitionedWallToGround() const { return bHasTransitionedWallToGround; }

	/** 本状态节点默认处理的表面分类（WallDrag 为 Wall，GroundDrag 为 Ground）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag")
	ESurfaceDragType ExpectedSurfaceType = ESurfaceDragType::Wall;

	/** 撞面进入摩擦阶段时的保底沿面初速（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float MinDragEntrySpeed = 950.0f;

	/** 按面摩擦沿线减速度（cm/s²）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "0"))
	float DragDeceleration = 0.0f;

	/** 按面摩擦最大持续时长硬上限（秒），到期自动转入甩飞。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "0.2", ForceUnits = "s"))
	float MaxDragDurationSeconds = 2.4f;

	/** 触发步进伤害、负荷累积、定向断裂与摩擦 Cue 的沿面推进步长（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "20", ForceUnits = "cm"))
	float DistanceStepIntervalCm = 110.0f;

	/** 双人同步起滑前的起滑延迟窗口（毫秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "0", ForceUnits = "ms"))
	float GrindDelayMs = 60.0f;

	/** 撞面后双人切入贴面折线起点的缓动吸合时长（毫秒）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "0", ForceUnits = "ms"))
	float PullDurationMs = 70.0f;

	/** 吸合缓动时间重映射指数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "0.05"))
	float PullEaseExponent = 0.5f;

	/** 同步起滑悬停等待期间的收敛限速（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "100", ForceUnits = "cm/s"))
	float MaxHoldSpeed = 900.0f;

	/** 墙面摩擦时攻方位于守方外法线外侧的附加间隙（cm）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ClampMin = "0", ForceUnits = "cm"))
	float WallPairNormalGap = 6.0f;

	/** 地面摩擦时攻方相对守方的侧向偏移（cm，沿表面侧轴 B）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ForceUnits = "cm"))
	float GroundPairLateralOffset = 54.0f;

	/** 地面摩擦时攻方相对守方的切向偏移（cm，沿切线 T）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ForceUnits = "cm"))
	float GroundPairTrailingOffset = -42.0f;

	/** 是否优先从墙面摩擦 CAS 资产第 0 帧根变换推导攻守相对偏移。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag")
	bool bDeriveWallOffsetFromCAS = true;

	/** 左墙贴墙摩擦期间攻方相对路径切线的水平偏角（度）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ForceUnits = "degrees"))
	float LeftWallAttackerYawOffsetFromTangent = 0.0f;

	/** 左墙贴墙摩擦期间守方相对路径切线的水平偏角（度）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ForceUnits = "degrees"))
	float LeftWallVictimYawOffsetFromTangent = 0.0f;

	/** 右墙贴墙摩擦期间攻方相对路径切线的水平偏角（度）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ForceUnits = "degrees"))
	float RightWallAttackerYawOffsetFromTangent = 0.0f;

	/** 右墙贴墙摩擦期间守方相对路径切线的水平偏角（度）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag", meta = (ForceUnits = "degrees"))
	float RightWallVictimYawOffsetFromTangent = 0.0f;

	/** 贴面摩擦期间首选的 Mover 底层模式名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag")
	FName PreferredGrindMode = FName(TEXT("Falling"));

	/** 贴面起滑失败时兜底转入的甩飞状态标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Drag")
	FGameplayTag FallbackFlingStateTag;

	/** 左墙贴墙摩擦循环 CAS 资产（ExternalTrajectory 驱动）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> LeftWallDragLoopSceneAsset;

	/** 右墙贴墙摩擦循环 CAS 资产（ExternalTrajectory 驱动，镜像版）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> RightWallDragLoopSceneAsset;

	/** 地面/斜坡摩擦循环 CAS 资产槽位（可选，留空时按回退开关处理）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Animation")
	TObjectPtr<UContextualAnimSceneAsset> GroundDragLoopSceneAsset;

	/** 当 GroundDragLoopSceneAsset 留空时是否回退复用墙面摩擦循环 CAS。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Animation")
	bool bUseWallSceneFallbackForGround = true;

	/** 按面摩擦每跨越一次步长施加给守方的步进效果（扣减生命并累积负荷 Load）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> DragTickEffect;

	/** 起滑帧交由 WallGrindAuthorityComponent 维护的眩晕效果。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> StunEffect;

	/** 起滑帧交由 WallGrindAuthorityComponent 维护的被抓效果。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Effects")
	TSubclassOf<UGameplayEffect> GrabbedEffect;

	/** 沿面步进局部定向断裂配置。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Destruction")
	FWallDragDestructionConfig DestructionConfig;

	/** 撞击表面瞬间触发的 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag DragImpactCueTag;

	/** 未匹配特定物理材质时触发的默认摩擦步进 GameplayCue 标签。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	FGameplayTag DefaultScrapeCueTag;

	/** 按物理材质类型区分的摩擦步进 GameplayCue 标签映射表。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (Categories = "GameplayCue"))
	TMap<TEnumAsByte<EPhysicalSurface>, FGameplayTag> SurfaceScrapeCueTags;

	/** 摩擦步进高频震屏目录标签（Camera.Shake.*）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (Categories = "Camera.Shake"))
	FGameplayTag DragStepCameraShakeTag;

	/** 摩擦步进震屏强度缩放。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Yan|WallDrag|Feedback", meta = (ClampMin = "0"))
	float DragStepCameraShakeScale = 0.55f;

protected:
	//~Begin UAbilityStateBase Interface
	UE_API virtual void OnStateEnter(UInteractionSessionComponent* Session, const FAbilityStateTransitionPayload& Payload) override;
	UE_API virtual void OnStateExit(UInteractionSessionComponent* Session, bool bWasCancelled, bool bIsTransitioningOut) override;
	UE_API virtual bool HandleTransitionRequested(const UAbilityStateTransition* Transition, FGameplayTag& InOutNextStateTag, FAbilityStateTransitionPayload& InOutPayload) override;
	//~End UAbilityStateBase Interface

private:
	void HandleWallGrindStarted(uint64 WallGrindSessionId, AActor* Target, ESurfaceDragType SurfaceType);
	void HandleWallGrindDistanceStep(AActor* Target, const FWallGrindDistanceStepSnapshot& Step);
	void StartExternalTrajectoryDragCAS(uint64 WallGrindSessionId, ESurfaceDragType SurfaceType);
	void HandleSurfaceStepFeedbackAndDestruction(const FWallGrindDistanceStepSnapshot& Step) const;
	void UnbindWallGrindCallbacks();

	TWeakObjectPtr<UMoverComponent> AttackerMover;
	TWeakObjectPtr<UMoverComponent> VictimMover;
	TWeakObjectPtr<UWallGrindAuthorityComponent> BoundWallGrindComp;
	TWeakObjectPtr<UMoverContextualAnimSceneActorComponent> ActiveDragSceneComp;

	FDelegateHandle WallGrindStartedHandle;
	FDelegateHandle WallGrindStepHandle;

	uint64 ActiveWallGrindSessionId = 0;
	uint64 PendingCarrySessionId = 0;
	uint64 ActivePairContactSessionId = 0;
	uint32 CarryUpdateSequence = 0;
	ESurfaceDragType ActiveSurfaceType = ESurfaceDragType::Wall;
	EWallDragWallSide ActiveWallSide = EWallDragWallSide::LeftWall;
	bool bHasTransitionedWallToGround = false;

	FVector CachedSurfaceTangent = FVector::ForwardVector;
	FVector CachedSurfaceNormal = FVector::UpVector;
	FVector CachedSurfaceLocation = FVector::ZeroVector;
};

#undef UE_API
