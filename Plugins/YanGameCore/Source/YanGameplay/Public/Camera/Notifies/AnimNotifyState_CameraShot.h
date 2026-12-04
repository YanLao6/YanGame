#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Camera/GameplayCameraTypes.h"
#include "Services/CameraActionInstanceID.h"
#include "AnimNotifyState_CameraShot.generated.h"

#define UE_API YANGAMEPLAY_API

class AActor;
class UCameraStateComponent;
class USkeletalMeshComponent;

/**
 * 动画区间运镜通知状态，面向 AnimMontage 与 ContextualAnimation（CAS）。
 *
 * 区间开始时按 ShotTag 向 UCameraStateComponent 压入运镜请求（可选自动解析 CAS 交互对手作为 FocusTarget）；
 * 区间结束或蒙太奇被打断混出时在 NotifyEnd 自动回收句柄，支持多角色并发播放同一蒙太奇互不串扰。
 */
UCLASS(MinimalAPI, Blueprintable, meta = (DisplayName = "Camera Shot (GameplayCameras)"))
class UAnimNotifyState_CameraShot : public UAnimNotifyState
{
	GENERATED_BODY()

public:
	/** 要激活的运镜或修饰器标签（Camera.Shot.* / Camera.Modifier.*）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (Categories = "Camera.Shot,Camera.Modifier"))
	FGameplayTag ShotTag;

	/** 是否自动从 UContextualAnimSceneActorComponent 绑定表中解析对手 Actor 作为 FocusTarget。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bAutoResolveContextualTarget = true;

	/** 可选指定 CAS 目标角色名；为空时自动选取交互场景中除自身外的首个有效 Actor。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (EditCondition = "bAutoResolveContextualTarget"))
	FName ContextualTargetRole = NAME_None;

	/** 优先级覆写；小于 0 时沿用 UCameraCatalogDataAsset 中的默认优先级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	int32 PriorityOverride = -1;

	/** 可选标量参数，写入 ShotScalarParam 变量供节点图驱动推拉节奏。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	float ScalarParam = 0.0f;

	/** 是否显式覆写运镜层级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bOverrideLayer = false;

	/** 显式覆写的运镜层级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (EditCondition = "bOverrideLayer"))
	ECameraShotLayer LayerOverride = ECameraShotLayer::Main;

	/** 可选在区间开始时同时触发一条镜头动作（如 Camera.Action.AimAtTarget），区间结束时自动停止。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera", meta = (Categories = "Camera.Action"))
	FGameplayTag OptionalActionTag;

	/** 是否仅在本地压入而不通过网络复制。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|Camera")
	bool bLocalOnly = false;

	//~Begin UAnimNotifyState Interface
	UE_API virtual void NotifyBegin(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, float TotalDuration, const FAnimNotifyEventReference& EventReference) override;
	UE_API virtual void NotifyEnd(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;
	UE_API virtual FString GetNotifyName_Implementation() const override;
	//~End UAnimNotifyState Interface

private:
	struct FActiveNotifyCameraState
	{
		TWeakObjectPtr<UCameraStateComponent> CameraState;
		FCameraShotHandle ShotHandle;
		FCameraActionInstanceID ActionID;
	};

	AActor* ResolveContextualTarget(const AActor* OwnerActor) const;
	void CleanupStaleEntries();

	// NotifyState 资产被多角色共享，必须按 MeshComp 隔离运行期句柄
	TMap<TWeakObjectPtr<USkeletalMeshComponent>, FActiveNotifyCameraState> ActiveStatesByMesh;
};

#undef UE_API
