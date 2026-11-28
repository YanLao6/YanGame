#pragma once

#include "CoreMinimal.h"
#include "GameplayAbilities/ModularGameplayAbility.h"
#include "TimerManager.h"
#include "MoverLaunchAbility.generated.h"

#define UE_API YANGAMEMOVER_API

class AYanHookProjectile;
class APawn;

/** 发射冲击弹丸。客户端预测表现，服务端按投射物首次阻挡命中施加击飞。 */
UCLASS(MinimalAPI)
class UMoverLaunchAbility : public UModularGameplayAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverLaunchAbility(const FObjectInitializer& Initializer);

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	/** 投射物类（蓝图子类中指定，复用 AYanHookProjectile 子类即可） */
	UPROPERTY(EditDefaultsOnly, Category = "Launch")
	TSubclassOf<AYanHookProjectile> ProjectileClass;

	/** 投射物飞行速度（cm/s） */
	UPROPERTY(EditDefaultsOnly, Category = "Launch", meta = (ClampMin = "100"))
	float ProjectileSpeed = 3000.f;

	/** 击飞速度大小（cm/s） */
	UPROPERTY(EditDefaultsOnly, Category = "Launch", meta = (ClampMin = "0"))
	float LaunchSpeed = 150.f;

	/**
	 * 击飞方向中向上分量的插值比例（0 = 纯水平，1 = 纯垂直）。
	 * 混合后再归一化，控制弹飞抛物线的仰角感。
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Launch", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float UpwardRatio = 0.4f;

	/** FLayeredMove_Launch 持续时间（毫秒） */
	UPROPERTY(EditDefaultsOnly, Category = "Launch", meta = (ClampMin = "0"))
	float LaunchDurationMs = 150.f;

private:
	UFUNCTION()
	UE_API void HandleProjectileHit(AYanHookProjectile* Projectile, const FHitResult& Hit);

	UFUNCTION()
	UE_API void HandleProjectileMissed(AYanHookProjectile* Projectile);

	void OnFlightExpired();

	UPROPERTY()
	TObjectPtr<AYanHookProjectile> PendingProjectile;

	FTimerHandle FlightTimer;
};

#undef UE_API
