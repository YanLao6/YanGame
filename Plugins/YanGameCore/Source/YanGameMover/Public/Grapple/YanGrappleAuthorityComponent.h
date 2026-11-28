#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"

#include "YanGrappleAuthorityComponent.generated.h"

#define UE_API YANGAMEMOVER_API

class AYanHookProjectile;
class UCharacterMoverComponent;
class FYanMoverAbilityAuth;

/** 跟踪服务端钩头的首次碰撞，并为本次激活计算双方牵引。 */
UCLASS(MinimalAPI, Blueprintable, ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UYanGrappleAuthorityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UYanGrappleAuthorityComponent();

	/** 绑定本次服务端技能激活生成的钩头，保留角色上已配置的组件。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Grappling")
	static UE_API UYanGrappleAuthorityComponent* TrackServerProjectile(AYanHookProjectile* Projectile, float MaxHookedSeconds, float SelfPullDelaySeconds);

	/** 结束与此钩头对应的会话。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Grappling")
	UE_API void StopTrackingProjectile(AYanHookProjectile* Projectile);

	//~Begin UActorComponent Interface
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~End UActorComponent Interface

protected:
	/** 朝汇合点的加速度，与 UChaosGrapplingMode 上的同名参数取齐。 */
	UPROPERTY(EditAnywhere, Category = "Grappling", meta = (ClampMin = "0", ForceUnits = "cm/s^2"))
	float PullAcceleration = 3000.0f;

	UPROPERTY(EditAnywhere, Category = "Grappling", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxPullSpeed = 2500.0f;

	UPROPERTY(EditAnywhere, Category = "Grappling", meta = (ClampMin = "0", ForceUnits = "cm"))
	float StopDistance = 80.0f;

	UPROPERTY(EditAnywhere, Category = "Grappling", meta = (ClampMin = "0.01", ForceUnits = "s"))
	float RefreshIntervalSeconds = 0.1f;

	UPROPERTY(EditAnywhere, Category = "Grappling|Security", meta = (ClampMin = "100", ForceUnits = "cm"))
	float MaxHookRange = 3800.0f;

	UPROPERTY(EditAnywhere, Category = "Grappling|Security", meta = (ClampMin = "0.1", ForceUnits = "s"))
	float MaxPullDurationSeconds = 2.5f;

private:
	UFUNCTION()
	UE_API void ConfirmFirstHit(AYanHookProjectile* Projectile, const FHitResult& Hit);

	UE_API void ResetSession();

	TSharedPtr<FYanMoverAbilityAuth> AbilityAuth;
	TWeakObjectPtr<AYanHookProjectile> TrackedProjectile;
	TWeakObjectPtr<UCharacterMoverComponent> OwnerMover;
	TWeakObjectPtr<UCharacterMoverComponent> TargetMover;
	FVector SurfaceAnchor = FVector::ZeroVector;
	double HookedAtSeconds = 0.0;
	double SelfPullAtSeconds = 0.0;
	double NextRefreshAtSeconds = 0.0;
	float HookedDurationSeconds = 0.0f;
	float SelfPullDelaySeconds = 0.0f;
	bool bHitResolved = false;
	bool bHitAccepted = false;
	bool bHitMoverPawn = false;
};

#undef UE_API
