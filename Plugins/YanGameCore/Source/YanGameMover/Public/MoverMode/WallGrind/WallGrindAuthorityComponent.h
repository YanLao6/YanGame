#pragma once

#include "Components/ActorComponent.h"
#include "GameplayEffectTypes.h"
#include "UObject/ObjectKey.h"

#include "WallGrindAuthorityComponent.generated.h"

#define UE_API YANGAMEMOVER_API

class FYanMoverAbilityAuth;
class UAbilitySystemComponent;
class UGameplayEffect;
class UMoverComponent;
class UNetworkPhysicsComponent;

/** 服务端按住窗口及双人推进的生命周期。由技能首次授权时添加，无须挂载到 Pawn 资产。 */
UCLASS(NotBlueprintable, Transient)
class UE_API UWallGrindAuthorityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	struct FSettings
	{
		float SearchRadius;
		float HalfAngleDegrees;
		float MinImpactSpeed;
		float WallProbeDistance;
		float PairSeparation;
		float StepDistance;
		float Deceleration;
		int32 MaxPoints;
		float GrindDelayMs;
	};

	UWallGrindAuthorityComponent();

	/** 开始等待输入与命中；仅首次有效命中消耗当前激活。 */
	static bool OpenWindow(UMoverComponent* Mover, const FSettings& InSettings,
		TSubclassOf<UGameplayEffect> InStunEffect, TSubclassOf<UGameplayEffect> InGrabbedEffect);

	/** GAS 解除发起方的按住窗口。 */
	static void CloseWindow(UMoverComponent* Mover);

	/** 服务端挣脱能力只允许当前被推方解除推进。 */
	static void BreakFree(AActor* Target);

	/** 双方从成功调度到清理期间均保有占用。 */
	static bool IsParticipant(const AActor* Actor);

	//~Begin UActorComponent Interface
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~End UActorComponent Interface

private:
	struct FPair
	{
		uint64 Id = 0;
		FObjectKey TargetKey;
		TWeakObjectPtr<AActor> Target;
		TWeakObjectPtr<UMoverComponent> TargetMover;
		TWeakObjectPtr<UNetworkPhysicsComponent> AttackerPhysics;
		TWeakObjectPtr<UNetworkPhysicsComponent> TargetPhysics;
		TWeakObjectPtr<UAbilitySystemComponent> TargetASC;
		TArray<FActiveGameplayEffectHandle, TInlineAllocator<2>> Effects;
		int32 StartFrame = INDEX_NONE;
		int32 EndFrame = INDEX_NONE;
		double StartDeadline = 0.0;
		double EndDeadline = 0.0;
		double BreakFreeAt = 0.0;
		bool bStarted = false;
		bool bEnding = false;
		bool bOwnsLooseGrabbedTag = false;

		void RemoveEffects();
	};

	void TryStartPair(FYanMoverAbilityAuth& Auth, FGameplayTag Channel);
	void UpdatePair(FYanMoverAbilityAuth* Auth, FGameplayTag Channel);
	void ApplyPairEffects(FPair& Current);
	void EndPair();
	void ClearPair();

	UFUNCTION()
	void OnTargetEndPlay(AActor* Actor, EEndPlayReason::Type Reason);

	bool bWaitingForHit = false;
	FSettings Settings{};
	TSharedPtr<FPair> Pair;
	TWeakObjectPtr<UMoverComponent> AttackerMover;

	UPROPERTY(Transient)
	TSubclassOf<UGameplayEffect> StunEffect;

	UPROPERTY(Transient)
	TSubclassOf<UGameplayEffect> GrabbedEffect;
};

#undef UE_API
