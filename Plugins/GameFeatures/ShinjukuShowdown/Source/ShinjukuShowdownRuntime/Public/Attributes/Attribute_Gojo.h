#pragma once

#include "AttributeSets/YanAttributeSet.h"
#include "GameplayEffect.h"
#include "Attribute_Gojo.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** Gojo 的蓄力属性；由服务器 GE 修改，Ability 只读取快照或明确清零。 */
UCLASS(MinimalAPI)
class UAttribute_Gojo : public UYanAttributeSet
{
	GENERATED_BODY()

public:
	ATTRIBUTE_ACCESSORS(UAttribute_Gojo, GojoBlue)
	ATTRIBUTE_ACCESSORS(UAttribute_Gojo, MaxGojoBlue)
	ATTRIBUTE_ACCESSORS(UAttribute_Gojo, GojoRed)
	ATTRIBUTE_ACCESSORS(UAttribute_Gojo, MaxGojoRed)

	/** 提供资产配置所需的属性引用，脚本不依赖 GameFeature 原生类的启动时序。 */
	UFUNCTION(BlueprintPure, Category = "Yan")
	static UE_API FGameplayAttribute GetBlueChargeAttribute();

	UFUNCTION(BlueprintPure, Category = "Yan")
	static UE_API FGameplayAttribute GetBlueMaximumAttribute();

	/** 提供红色蓄力上限的资产引用。 */
	UFUNCTION(BlueprintPure, Category = "Yan")
	static UE_API FGameplayAttribute GetRedMaximumAttribute();

	//~Begin UObject Interface
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~End UObject Interface

	//~Begin UAttributeSet Interface
	UE_API virtual void PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) override;
	UE_API virtual void PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const override;
	UE_API virtual void PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data) override;
	//~End UAttributeSet Interface

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_GojoBlue, Category = "Yan")
	FGameplayAttributeData GojoBlue = 0.0f;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxGojoBlue, Category = "Yan")
	FGameplayAttributeData MaxGojoBlue = 100.0f;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_GojoRed, Category = "Yan")
	FGameplayAttributeData GojoRed = 0.0f;

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxGojoRed, Category = "Yan")
	FGameplayAttributeData MaxGojoRed = 100.0f;

private:
	UFUNCTION()
	void OnRep_GojoBlue(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MaxGojoBlue(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_GojoRed(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MaxGojoRed(const FGameplayAttributeData& OldValue);

	void ClampAttribute(const FGameplayAttribute& Attribute, float& Value) const;
};

#undef UE_API
