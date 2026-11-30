#pragma once

#include "Abilities/YanGameplayAbility.h"
#include "Engine/TimerHandle.h"
#include "InputCoreTypes.h"

#include "KinesisInputAbilities.generated.h"

#define UE_API YANGAMEMOVER_API

class APlayerController;
class UGameplayEffect;

/** 锁定控制目标与目的地，在有效松手时提交念力手势。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UKinesisControlAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UKinesisControlAbility();

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis")
	FKey PushKey;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis")
	FKey PullKey;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis")
	FKey DestinationKey;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (ClampMin = "0.001"))
	float ModifierPollInterval = 0.02f;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (ClampMin = "0"))
	float ModifierLookbackSeconds = 0.1f;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (Categories = "Event.Kinesis"))
	FGameplayTag KinesisEventTag;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (ClampMin = "0"))
	float MinGestureDegrees = 3.f;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (ClampMin = "0"))
	float EngageThreshold = 0.2f;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (ClampMin = "0", ForceUnits = "cm"))
	float TargetMaxDistance = 1000.f;

	UPROPERTY(EditDefaultsOnly, Category = "Kinesis", meta = (ClampMin = "0", ClampMax = "1"))
	float TargetScreenRadiusRatio = 0.1f;

	/** 会话正式成立时触发；没有锁定目标时参数为空。 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Kinesis")
	UE_API void OnControlEngaged(AActor* LockedTarget);

	/** 指定目的地时触发本地反馈。 */
	UFUNCTION(BlueprintImplementableEvent, Category = "Kinesis")
	UE_API void OnDestinationLocked(AActor* Destination);

protected:
	//~Begin UYanGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UYanGameplayAbility Interface

private:
	void HandleEngaged();
	void PollModifierKeys();
	void SendKinesisEvent();
	float ResolveGestureAngle() const;
	APlayerController* GetOwningPlayerController() const;

	TWeakObjectPtr<AActor> SessionAvatar;
	TWeakObjectPtr<AActor> ControlledTarget;
	TWeakObjectPtr<AActor> LockedDestination;
	FTimerHandle ModifierPollTimer;
	FTimerHandle EngageTimer;
	FRotator GestureStartRotation = FRotator::ZeroRotator;
	double LastPushDownTime = -1.0;
	double LastPullDownTime = -1.0;
	bool bTrackingGesture = false;
	bool bEngaged = false;
	bool bDestinationKeyDown = false;
};

/** 服务端对视线锥内无遮挡的战斗 Pawn 施加一次朝施法者的速度。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UKineticPullAbility : public UYanGameplayAbility
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0", ForceUnits = "cm"))
	float MaxDistance = 1500.f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0", ForceUnits = "cm"))
	float MinDistance = 400.f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0", ClampMax = "180"))
	float ConeHalfAngleDegrees = 45.f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float NearPullSpeed = 0.f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float FarPullSpeed = 2400.f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0.01"))
	float SpeedDistanceExponent = 1.f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "0", ClampMax = "1"))
	float UpwardRatio = 0.25f;

	UPROPERTY(EditDefaultsOnly, Category = "KineticPull", meta = (ClampMin = "1"))
	int32 MaxTargets = 8;

	/** 对目标施加的击飞 GameplayEffect；由效果决定免疫、阵营等规则。 */
	UPROPERTY(EditDefaultsOnly, Category = "KineticPull")
	TSubclassOf<UGameplayEffect> PullEffect;

	/** 仅在本地控制端触发施法表现。 */
	UFUNCTION(BlueprintImplementableEvent, Category = "KineticPull")
	UE_API void OnPullCast();

protected:
	//~Begin UYanGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void K2_InputReleased_Implementation() override;
	//~End UYanGameplayAbility Interface

private:
	void PullTargetsInCone(AActor& Avatar) const;
	FVector ComputePullVelocity(const FVector& TargetLocation, const FVector& ViewLocation) const;
};

#undef UE_API
