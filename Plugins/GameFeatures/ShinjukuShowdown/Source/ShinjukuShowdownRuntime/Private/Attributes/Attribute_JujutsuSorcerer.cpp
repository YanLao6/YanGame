#include "Attributes/Attribute_JujutsuSorcerer.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Attribute_JujutsuSorcerer)

void UAttribute_JujutsuSorcerer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION_NOTIFY(UAttribute_JujutsuSorcerer, Domain, COND_None, REPNOTIFY_Always);
}

void UAttribute_JujutsuSorcerer::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
    Super::PreAttributeChange(Attribute, NewValue);
    if (Attribute == GetDomainAttribute())
    {
        NewValue = FMath::IsFinite(NewValue) ? FMath::Clamp(NewValue, 0.f, 100.f) : 0.f;
    }
}

void UAttribute_JujutsuSorcerer::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const
{
    Super::PreAttributeBaseChange(Attribute, NewValue);
    if (Attribute == GetDomainAttribute())
    {
        NewValue = FMath::IsFinite(NewValue) ? FMath::Clamp(NewValue, 0.f, 100.f) : 0.f;
    }
}

void UAttribute_JujutsuSorcerer::OnRep_Domain(const FGameplayAttributeData& OldValue)
{
    GAMEPLAYATTRIBUTE_REPNOTIFY(UAttribute_JujutsuSorcerer, Domain, OldValue);
}
