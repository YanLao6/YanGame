#pragma once

#include "Abilities/Ability_Charge.h"

#include "GameplayAbility_GojoRed.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

class AGojoAttractOrb;
struct FGameplayAbilityTargetDataHandle;

/**
 * 赫（右键）：蓄力后朝屏幕中心瞄准的位置射出红球。
 *
 * 本地控制端沿相机中心射线检测，把命中结果作为 TargetData 交给服务器，
 * 服务器按自己计时的蓄力档位截断射程后结算。红球飞到命中点才生效：
 * 命中 Pawn 则红球挂到对方 HitAttachSocket 上，对方沿射线方向获得对应档位的瞬时速度并短时间内无法落地，红球随后消失；
 * 射线先碰到苍吸引球（任何阶段）时，红球飞抵后与之一同在碰撞点爆炸。
 */
UCLASS(MinimalAPI)
class UGameplayAbility_GojoRed : public UAbility_Charge
{
	GENERATED_BODY()

public:
	UE_API explicit UGameplayAbility_GojoRed(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 按蓄力档位计算射程（cm）。 */
	UE_API float GetRangeForTier(int32 Tier) const;

	/** 按蓄力档位计算击飞水平速度（cm/s）。 */
	UE_API float GetLaunchSpeedForTier(int32 Tier) const;

	/** 检测射线穿过的最近苍吸引球；若比 InOutHit 更近则替换命中结果。 */
	static UE_API void TraceAttractOrbsInWorld(const UWorld* World, FHitResult& InOutHit);

	//~Begin UGameplayAbility Interface
	UE_API virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;
	UE_API virtual void EndAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, bool bReplicateEndAbility, bool bWasCancelled) override;
	//~End UGameplayAbility Interface

protected:
	//~Begin UAbility_Charge Interface
	UE_API virtual void OnChargeReleased(float ChargeSeconds) override;
	//~End UAbility_Charge Interface

	/** 最低档与最高档的射程（cm） */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoRed")
	FVector2D RangeByCharge = FVector2D(1000.0f, 6000.0f);

	/** 命中后红球附着的骨骼 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoRed")
	FName HitAttachSocket = TEXT("spine_05");

	/** 最低档与最高档施加给被命中者的瞬时速度（cm/s），覆盖其当前速度 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoRed")
	FVector2D LaunchSpeedByCharge = FVector2D(1000.0f, 2000.0f);

	/** 在射线方向速度之外额外附加的竖直向上速度（cm/s），不随档位变化 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoRed")
	float LaunchUpSpeed = 1000.0f;

	/** 被命中后禁止落地的时长，避免水平速度被地面摩擦立即吃掉 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoRed", Meta = (ClampMin = "0.0", ForceUnits = "s"))
	float NoLandingDuration = 0.3f;

	/** 命中后红球在对方身上停留的时长，覆盖 sim action 的调度延迟 */
	UPROPERTY(EditDefaultsOnly, Category = "Yan|GojoRed", Meta = (ClampMin = "0.0", ForceUnits = "s"))
	float OrbLingerTime = 0.3f;

private:
	// 服务器：收到本地控制端上传的瞄准结果
	void OnTargetDataReady(const FGameplayAbilityTargetDataHandle& Data, FGameplayTag ApplicationTag);

	// 服务器：按服务器蓄力档位截断射程，让红球飞向命中点
	void AuthFire(const FHitResult& AimHit);

	// 服务器：红球飞抵命中 Pawn
	void AuthHandleOrbArrived(TWeakObjectPtr<APawn> WeakTarget, FVector Direction);

	// 服务器：红球飞抵苍吸引球，两球一同爆炸
	void AuthHandleAttractOrbHit(TWeakObjectPtr<AGojoAttractOrb> WeakAttractOrb);

	float GetRange(float ChargeSeconds) const;

	FDelegateHandle TargetDataHandle;

	// 服务器：发射时冻结的蓄力档位，红球飞行期间蓄力计时仍在走
	int32 FiredTier = 0;
};

#undef UE_API
