#pragma once

#include "Components/ActorComponent.h"
#include "Throw/ThrowSimulationTypes.h"
#include "ThrowComponent.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class UAnimInstance;
class UAnimMontage;
class UGameplayEffect;
struct FMoverInputCmdContext;
struct FMoverSyncState;
struct FMoverTimeStep;

/**
 * 固定双人平地对局的投技配置、按键输入、游戏线程表现和确认结算。
 * 与使用投技后端的 Mover 并列挂载；双方须使用 Resimulation、同一固定物理步并关闭 bubble resim。
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class UThrowComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** 同一世界内唯一的正数配对编号；0 为未配置，后端不会开始仿真。初始化后不得更改。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	int32 ThrowPairId = 0;

	/** 配对槽位只能为 0 或 1；服务器与所有客户端必须一致。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta = (ClampMin = "-1", ClampMax = "1"))
	int32 FighterSlot = INDEX_NONE;

	/** 配对双方使用槽位 0 的配置；运行时不可更改。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	FThrowRules ThrowRules;

	/** 使用无 Root Motion、无玩法 Notify 的表现蒙太奇；进度直接取仿真帧。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	TMap<EThrowPhase, TObjectPtr<UAnimMontage>> AttackerMontages;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	TMap<EThrowPhase, TObjectPtr<UAnimMontage>> VictimMontages;

	/** 仅在外部对局规则确认该帧不可再回滚后，由 CommitConfirmedThrow 应用。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	TSubclassOf<UGameplayEffect> ConfirmedDamageEffect;

	UPROPERTY(BlueprintReadOnly, Transient)
	FThrowSyncState ThrowState;

	UPROPERTY(BlueprintReadOnly, Transient)
	int32 ThrowSimulationFrame = INDEX_NONE;

	/** 免费普通投的按键入口；拆投也使用同一输入，不依赖当前 GAS 激活期。 */
	UE_API void RequestThrowPress();

	/** 输入生产者持续写入最近按键序号；不读取表现状态决定输入是否有效。 */
	UE_API void WriteThrowInput(FMoverInputCmdContext& InputCmd) const;

	/** 后端在游戏线程消费输出，包含回滚后的纠正结果。 */
	UE_API void ConsumeThrowOutput(const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, UThrowComponent* PairedThrowComponent);

	/**
	 * 由服务器对局管理器提交已最终确认的投技；本组件不会自行假定网络物理帧已最终确认。
	 * 可按 Completions 中任意尚未提交的序号逐项调用，不要求按序号顺序提交。
	 * 调用方必须保证 ConfirmedThroughFrame 及以前不会再重演；血量不属于本投技同步状态。
	 */
	UE_API bool CommitConfirmedThrow(UThrowComponent* Victim, uint32 Sequence, int32 ConfirmedThroughFrame);

protected:
	//~Begin UActorComponent Interface
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	//~End UActorComponent Interface

private:
	friend class FThrowSettlementTest;

	// 从当前纠正后的历史选择尚未提交、目标及确认帧均匹配的事件。
	const FThrowCompletion* FindPendingCompletion(uint32 Sequence, int32 TargetSlot, int32 ConfirmedThroughFrame) const;
	void UpdateThrowPresentation(const FMoverTimeStep& TimeStep);
	void StopThrowPresentation();

	uint32 PressSequence = 0;
	// 已最终提交的副作用不回滚，逐事件去重允许确认请求乱序到达。
	TSet<uint32> CommittedSequences;

	UPROPERTY(Transient)
	TWeakObjectPtr<UThrowComponent> CompletedTarget;

	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> PlayingThrowMontage;

	UPROPERTY(Transient)
	TWeakObjectPtr<UAnimInstance> PlayingAnimInstance;
};

#undef UE_API
