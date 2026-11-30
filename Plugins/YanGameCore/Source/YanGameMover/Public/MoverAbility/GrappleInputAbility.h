#pragma once

#include "MoverAbility/MoverInputAbility.h"

#include "GrappleInputAbility.generated.h"

#define UE_API YANGAMEMOVER_API

class APawn;
class AYanHookProjectile;
class UCharacterMoverComponent;
class UYanGrappleAuthorityComponent;

/** 发射预测钩头、采集牵引输入并由服务端钩头确认首次命中。 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable)
class UMoverGrappleInputAbility : public UMoverInputAbility
{
	GENERATED_BODY()

public:
	UE_API UMoverGrappleInputAbility();

	/** 由技能 Blueprint 配置的钩头类。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover|Grappling")
	TSubclassOf<AYanHookProjectile> HookProjectileClass;

	/** 钩头飞行速度（cm/s）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover|Grappling", meta = (ClampMin = "100"))
	float HookTravelSpeed = 2000.f;

	/** 从命中开始的最长钩锁时长，包含等待对方起拉的时间。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover|Grappling", meta = (ClampMin = "0.1"))
	float MaxGrapplingDurationSeconds = 2.f;

	/** 双方互拉时，发起者为目标侧的网络调度预留的时间。 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|Mover|Grappling", meta = (ClampMin = "0", ForceUnits = "ms"))
	float TargetPullSyncDelayMs = 300.f;

protected:
	//~Begin UMoverInputAbility Interface
	UE_API virtual void ActivateMoverInput() override;
	UE_API virtual void OnMoverComponentSetNative(UMoverComponent* OldMoverComp, UMoverComponent* NewMoverComp) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	UE_API virtual void ProduceMoverInput_Implementation(UMoverComponent* MoverComp, int32 SimTimeMs, FMoverInputCmdContext& InputCmd) override;
	//~End UMoverInputAbility Interface

private:
	UFUNCTION()
	void HandleMovementModeChanged(const FName& PreviousMode, const FName& NewMode);

	UFUNCTION()
	void HandlePostFinalize(const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	UFUNCTION()
	void HandleHookHit(AYanHookProjectile* Projectile, const FHitResult& Hit);

	UFUNCTION()
	void HandleHookMissed(AYanHookProjectile* Projectile);

	void ResetGrapple();
	void RequestEndAbility();
	void FlushEndRequest();
	bool ShouldSelfPullYet(const UMoverComponent& MoverComp, bool bPullTarget);

	UPROPERTY(Transient)
	TObjectPtr<AYanHookProjectile> PendingProjectile;

	TWeakObjectPtr<UYanGrappleAuthorityComponent> ServerGrapple;
	TWeakObjectPtr<APawn> HookedPawn;
	TWeakObjectPtr<UCharacterMoverComponent> HookedMoverComp;
	FTimerHandle EndRequestTimer;
	FVector AnchorPoint = FVector::ZeroVector;
	double SelfPullStartSimTimeMs = -1.0;
	float HookedTimeAccumSeconds = 0.f;
	bool bIsHooked = false;
	bool bHookedMoverPawn = false;
	bool bEndRequested = false;
};

#undef UE_API
