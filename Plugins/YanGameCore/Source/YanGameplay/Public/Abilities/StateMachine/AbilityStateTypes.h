#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"

#include "AbilityStateTypes.generated.h"

class AActor;
class UGameplayEffect;

/** 状态切换携带的强类型上下文，通过 FInstancedStruct 与具体技能业务结构体完全解耦。 */
USTRUCT(BlueprintType)
struct FAbilityStateTransitionPayload
{
	GENERATED_BODY()

	/** 交互关联的目标 Actor（如被抓守方）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	TObjectPtr<AActor> TargetActor;

	/** 触发本次状态切换的原因标签（可选）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FGameplayTag ReasonTag;

	/** 具体技能自定义的强类型附加数据。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FInstancedStruct ExtraData;

	void Reset()
	{
		TargetActor = nullptr;
		ReasonTag = FGameplayTag();
		ExtraData.Reset();
	}
};

/** 单个状态转换器的评估输出。 */
USTRUCT(BlueprintType)
struct FAbilityStateTransitionResult
{
	GENERATED_BODY()

	/** 本次评估是否触发状态切换。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	bool bShouldTransition = false;

	/** 目标下一状态的标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FGameplayTag NextStateTag;

	/** 传递给下一状态的上下文载荷。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FAbilityStateTransitionPayload Payload;

	static FAbilityStateTransitionResult NoTransition()
	{
		return FAbilityStateTransitionResult();
	}

	static FAbilityStateTransitionResult TransitionTo(const FGameplayTag& InNextStateTag, const FAbilityStateTransitionPayload& InPayload = FAbilityStateTransitionPayload())
	{
		FAbilityStateTransitionResult Result;
		Result.bShouldTransition = InNextStateTag.IsValid();
		Result.NextStateTag = InNextStateTag;
		Result.Payload = InPayload;
		return Result;
	}
};

/** 启动多阶段交互会话时的共享资源与安全监听配置。 */
USTRUCT(BlueprintType)
struct FInteractionSessionInitParams
{
	GENERATED_BODY()

	/** 本次会话的交互对象（如被抓目标）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	TObjectPtr<AActor> Victim;

	/** 需要跨状态零空窗监测松键的输入标签（如按墙摩擦技能键）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FGameplayTag TrackedReleaseInputTag;

	/** 会话期间挂在攻方上的共享活跃效果（留空时退化为 AttackerActiveLooseTag）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	TSubclassOf<UGameplayEffect> AttackerActiveEffect;

	/** AttackerActiveEffect 为空时由会话组件维护的攻方活跃标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FGameplayTag AttackerActiveLooseTag;

	/** 会话期间挂在守方上的被抓控制效果（跨状态保持，零空窗）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	TSubclassOf<UGameplayEffect> VictimGrabbedEffect;

	/** 会话初期挂在守方上的眩晕效果（可由业务阶段在接管时提前移除）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	TSubclassOf<UGameplayEffect> VictimStunEffect;

	/** 守方控制效果未授予被抓标签时的兜底标签（如 Status.Grabbed）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FGameplayTag VictimGrabbedLooseTag;

	/** 攻方持有任意下列标签时视为被第三方打断并立即中止会话。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	FGameplayTagContainer AttackerInterruptTags;

	/** 攻方是否保持自身偏好视角；关闭时强制切至第三人称。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	bool bAttackerKeepPreferredPerspective = true;

	/** 守方在会话期间是否强制切至第三人称以防眩晕。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	bool bVictimForceThirdPerson = true;

	/** 会话视角覆写栈优先级。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Yan|StateMachine")
	int32 CameraPerspectiveOverridePriority = 50;
};
