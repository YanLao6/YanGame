#include "DataAsset/Fragments/PawnDataFragment_MoverSets.h"

#include "ChaosMover/ChaosMovementMode.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "DataAsset/MoverSet.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PawnDataFragment_MoverSets)

bool UPawnDataFragment_MoverSets::ValidateConfiguration(TArray<FText>& Errors) const
{
	const int32 InitialErrorCount = Errors.Num();
	TSet<FName> ModeNames;
	TSet<UClass*> SettingsClasses;
	TArray<const FMovementModifierBase*> Modifiers;
	for (const UMoverSet* Set : MoverSets)
	{
		if (!IsValid(Set))
		{
			Errors.Add(NSLOCTEXT("MoverSets", "NullSet", "Mover sets must not contain null assets."));
			continue;
		}
		Set->ValidateConfiguration(Errors);
		for (const auto& Entry : Set->MovementModes)
		{
			if (ModeNames.Contains(Entry.Key))
			{
				Errors.Add(FText::Format(NSLOCTEXT("MoverSets", "DuplicateMode", "Mode {0} is provided by more than one set."), FText::FromName(Entry.Key)));
			}
			ModeNames.Add(Entry.Key);
		}
		for (const FMoverSetSharedSettings& Entry : Set->SharedSettings)
		{
			if (SettingsClasses.Contains(Entry.SettingsClass.Get()))
			{
				Errors.Add(NSLOCTEXT("MoverSets", "DuplicateSettings", "A shared settings class must be configured by only one set."));
			}
			SettingsClasses.Add(Entry.SettingsClass.Get());
		}
		for (const FInstancedStruct& Entry : Set->InitialModifiers)
		{
			if (const FMovementModifierBase* Modifier = Entry.GetPtr<FMovementModifierBase>())
			{
				for (const FMovementModifierBase* Previous : Modifiers)
				{
					if (Modifier->Matches(Previous) || Previous->Matches(Modifier))
					{
						Errors.Add(NSLOCTEXT("MoverSets", "MatchingModifiers", "Initial modifiers must not match each other; Mover only keeps one matching modifier active."));
					}
				}
				Modifiers.Add(Modifier);
			}
		}
	}
	return Errors.Num() == InitialErrorCount;
}

#if WITH_EDITOR
EDataValidationResult UPawnDataFragment_MoverSets::IsFragmentValid(FDataValidationContext& Context) const
{
	TArray<FText> Errors;
	ValidateConfiguration(Errors);
	for (const FText& Error : Errors)
	{
		Context.AddError(Error);
	}
	return Errors.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid;
}
#endif
