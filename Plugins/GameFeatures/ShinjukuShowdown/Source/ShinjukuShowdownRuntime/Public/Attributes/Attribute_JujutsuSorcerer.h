#pragma once

#include "AttributeSets/YanAttributeSet.h"
#include "Attribute_JujutsuSorcerer.generated.h"

#define UE_API SHINJUKUSHOWDOWNRUNTIME_API

/** 术师共享的领域资源，由服务器 GameplayEffect 修改。 */
UCLASS(MinimalAPI)
class UAttribute_JujutsuSorcerer : public UYanAttributeSet
{
    GENERATED_BODY()
public:
    ATTRIBUTE_ACCESSORS(UAttribute_JujutsuSorcerer, Domain)

    UPROPERTY(BlueprintReadOnly, ReplicatedUsing=OnRep_Domain)
    FGameplayAttributeData Domain = 0.f;

    //~Begin UObject Interface
    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    //~End UObject Interface
    //~Begin UAttributeSet Interface
    UE_API virtual void PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) override;
    UE_API virtual void PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const override;
    //~End UAttributeSet Interface
private:
    UFUNCTION()
    void OnRep_Domain(const FGameplayAttributeData& OldValue);
};

#undef UE_API
