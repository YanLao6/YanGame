#include "Attributes/Attribute_Gojo.h"

#include "AbilitySystemBlueprintLibrary.h"
#include "GameplayEffectExtension.h"
#include "Net/UnrealNetwork.h"
#include "NativeGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Attribute_Gojo)

UE_DEFINE_GAMEPLAY_TAG_STATIC(Input_UpBlue, "InputTag.ShinjukuShowdown.Blue.Charge");
UE_DEFINE_GAMEPLAY_TAG_STATIC(Input_SpawnBlue, "InputTag.ShinjukuShowdown.Blue.Spawn");
UE_DEFINE_GAMEPLAY_TAG_STATIC(Event_ControlBlue, "Event.ShinjukuShowdown.Blue.StartControl");
UE_DEFINE_GAMEPLAY_TAG_STATIC(Ability_UpBlue, "Ability.ShinjukuShowdown.Blue.Charge");
UE_DEFINE_GAMEPLAY_TAG_STATIC(Ability_SpawnBlue, "Ability.ShinjukuShowdown.Blue.Spawn");
UE_DEFINE_GAMEPLAY_TAG_STATIC(Ability_ControlBlue, "Ability.ShinjukuShowdown.Blue.Control");

FGameplayAttribute UAttribute_Gojo::GetBlueChargeAttribute()
{
	return GetGojoBlueAttribute();
}

FGameplayAttribute UAttribute_Gojo::GetBlueMaximumAttribute()
{
	return GetMaxGojoBlueAttribute();
}

void UAttribute_Gojo::ClampAttribute(const FGameplayAttribute& Attribute, float& Value) const
{
	if (Attribute == GetGojoBlueAttribute())
	{
		Value = FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, FMath::Max(GetMaxGojoBlue(), 1.0f)) : 0.0f;
	}
	else if (Attribute == GetMaxGojoBlueAttribute())
	{
		Value = FMath::IsFinite(Value) ? FMath::Max(Value, 1.0f) : 1.0f;
	}
}

void UAttribute_Gojo::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
	Super::PreAttributeChange(Attribute, NewValue);
	ClampAttribute(Attribute, NewValue);
}

void UAttribute_Gojo::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const
{
	Super::PreAttributeBaseChange(Attribute, NewValue);
	ClampAttribute(Attribute, NewValue);
}

void UAttribute_Gojo::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
	Super::PostGameplayEffectExecute(Data);
	if (Data.EvaluatedData.Attribute == GetGojoBlueAttribute() || Data.EvaluatedData.Attribute == GetMaxGojoBlueAttribute())
	{
		SetGojoBlue(FMath::Clamp(GetGojoBlue(), 0.0f, GetMaxGojoBlue()));
	}
}

void UAttribute_Gojo::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION_NOTIFY(UAttribute_Gojo, GojoBlue, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UAttribute_Gojo, MaxGojoBlue, COND_None, REPNOTIFY_Always);
}

void UAttribute_Gojo::OnRep_GojoBlue(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UAttribute_Gojo, GojoBlue, OldValue);
}

void UAttribute_Gojo::OnRep_MaxGojoBlue(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UAttribute_Gojo, MaxGojoBlue, OldValue);
}
