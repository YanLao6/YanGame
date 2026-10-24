#include "DataAsset/MoverSet.h"

#include "ChaosMover/ChaosMovementMode.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverSet)

namespace
{
	void ValidateTransition(const UBaseMovementModeTransition* Transition, TArray<FText>& Errors)
	{
		if (!IsValid(Transition) || !Transition->IsA<UChaosMovementModeTransition>() || !Transition->bSupportsAsync)
		{
			Errors.Add(FText::Format(NSLOCTEXT("MoverSets", "InvalidTransition", "Transition {0} must be a valid asynchronous Chaos transition."), FText::FromString(GetNameSafe(Transition))));
		}
	}
}

bool UMoverSet::ValidateConfiguration(TArray<FText>& Errors) const
{
	const int32 InitialErrorCount = Errors.Num();
	for (const auto& Entry : MovementModes)
	{
		if (Entry.Key.IsNone() || !IsValid(Entry.Value) || !Entry.Value->bSupportsAsync)
		{
			Errors.Add(FText::Format(NSLOCTEXT("MoverSets", "InvalidMode", "Mode {0} must have a name and a valid asynchronous Chaos mode template."), FText::FromName(Entry.Key)));
			continue;
		}
		for (const UBaseMovementModeTransition* Transition : Entry.Value->Transitions)
		{
			ValidateTransition(Transition, Errors);
		}
	}
	for (const UChaosMovementModeTransition* Transition : GlobalTransitions)
	{
		ValidateTransition(Transition, Errors);
	}
	for (const FMoverSetModeTransitions& Entry : ModeTransitions)
	{
		for (const UChaosMovementModeTransition* Transition : Entry.Transitions)
		{
			ValidateTransition(Transition, Errors);
		}
	}
	for (const FMoverSetSharedSettings& Entry : SharedSettings)
	{
		if (!Entry.SettingsClass || !IsValid(Entry.Settings) || Entry.Settings->GetClass() != Entry.SettingsClass
			|| !Entry.SettingsClass->ImplementsInterface(UMovementSettingsInterface::StaticClass()))
		{
			Errors.Add(NSLOCTEXT("MoverSets", "InvalidSettings", "Shared settings must have a matching template implementing MovementSettingsInterface."));
		}
	}
	for (const FInstancedStruct& Entry : InitialModifiers)
	{
		const FMovementModifierBase* Modifier = Entry.GetPtr<FMovementModifierBase>();
		if (!Modifier || Entry.GetScriptStruct() == FMovementModifierBase::StaticStruct()
			|| Modifier->GetScriptStruct() != Entry.GetScriptStruct() || !FMath::IsFinite(Modifier->DurationMs))
		{
			Errors.Add(NSLOCTEXT("MoverSets", "InvalidModifier", "Initial modifiers must be concrete MovementModifier structs with finite duration and a matching GetScriptStruct implementation."));
		}
	}
	return Errors.Num() == InitialErrorCount;
}

#if WITH_EDITOR
void UMoverSet::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	for (FMoverSetSharedSettings& Entry : SharedSettings)
	{
		UClass* SettingsClass = Entry.SettingsClass.Get();
		if (!SettingsClass || SettingsClass->HasAnyClassFlags(CLASS_Abstract)
			|| !SettingsClass->ImplementsInterface(UMovementSettingsInterface::StaticClass()))
		{
			Entry.Settings = nullptr;
		}
		else if (!Entry.Settings || Entry.Settings->GetClass() != SettingsClass)
		{
			Entry.Settings = NewObject<UObject>(this, SettingsClass, NAME_None, RF_Transactional);
		}
	}
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
}

EDataValidationResult UMoverSet::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult SuperResult = Super::IsDataValid(Context);
	TArray<FText> Errors;
	ValidateConfiguration(Errors);
	for (const FText& Error : Errors)
	{
		Context.AddError(Error);
	}
	return Errors.IsEmpty() && SuperResult != EDataValidationResult::Invalid ? EDataValidationResult::Valid : EDataValidationResult::Invalid;
}
#endif
