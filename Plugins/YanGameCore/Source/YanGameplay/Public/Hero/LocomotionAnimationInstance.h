#pragma once

#include "Animation/AnimInstance.h"
#include "GameplayEffectTypes.h"
#include "Misc/Optional.h"
#include "LocomotionAnimationInstance.generated.h"


class UAbilitySystemComponent;

/** 为自带运动学数据层的分层 Locomotion ABP 提供 Mover 和 GAS 读数。 */
UCLASS(BlueprintType, Blueprintable)
class YANGAMEPLAY_API ULocomotionAnimationInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "GameplayTags")
	FGameplayTagBlueprintPropertyMap GameplayTagPropertyMap;

	UPROPERTY(BlueprintReadOnly, Category = "Character State Data")
	float GroundDistance = -1.f;

	UPROPERTY(BlueprintReadOnly, Category = "Mover State")
	bool bMoverIsOnGround = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mover State")
	bool bMoverIsCrouching = false;

	UPROPERTY(BlueprintReadOnly, Category = "Mover State")
	bool bMoverIsSliding = false;

	/** 水平移动意图，供 ABP 的急转方向判定使用。 */
	UPROPERTY(BlueprintReadOnly, Category = "Mover State")
	FVector MoverAcceleration = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Mover State")
	float MoverGravityZ = -980.f;

	UPROPERTY(BlueprintReadOnly, Category = "Mover State")
	FVector MoverLastUpdateVelocity = FVector::ZeroVector;

	UPROPERTY(EditDefaultsOnly, Category = "Mover Braking")
	bool bMoverUseSeparateBrakingFriction = false;

	UPROPERTY(EditDefaultsOnly, Category = "Mover Braking")
	float MoverBrakingFriction = 0.f;

	UPROPERTY(EditDefaultsOnly, Category = "Mover Braking")
	float MoverGroundFriction = 8.f;

	UPROPERTY(EditDefaultsOnly, Category = "Mover Braking")
	float MoverBrakingFrictionFactor = 2.f;

	UPROPERTY(EditDefaultsOnly, Category = "Mover Braking")
	float MoverBrakingDeceleration = 2000.f;

protected:
	//~Begin UAnimInstance Interface
	virtual void NativeInitializeAnimation() override;
	virtual void NativeUninitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	//~End UAnimInstance Interface

private:
	void UpdateTagPropertyMap(UAbilitySystemComponent* ASC);

	TWeakObjectPtr<APawn> OwnerPawn;
	TWeakObjectPtr<UAbilitySystemComponent> BoundASC;
	// 绑定只发生在运行时副本，销毁副本时解除 ASC 委托，保留资产内配置不变。
	TOptional<FGameplayTagBlueprintPropertyMap> BoundTagPropertyMap;
};

