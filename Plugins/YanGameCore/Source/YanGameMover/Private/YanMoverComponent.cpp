// Fill out your copyright notice in the Description page of Project Settings.


#include "YanMoverComponent.h"

#include "YanChaosMoverBackend.h"
#include "ActorComponent/ModularPawnComponent.h"
#include "ChaosMover/ChaosMovementMode.h"
#include "ChaosMover/ChaosMovementModeTransition.h"
#include "ChaosMover/ChaosMoverLog.h"
#include "DataAsset/Fragments/PawnDataFragment_MoverSets.h"
#include "DataAsset/ModularPawnData.h"
#include "DataAsset/MoverSet.h"
#include "Engine/Engine.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(YanMoverComponent)

UYanMoverComponent::UYanMoverComponent()
{
	// 后端决定仿真类，替换后端是接入项目仿真的唯一入口
	BackendClass = UYanChaosMoverBackendComponent::StaticClass();
}

void UYanMoverComponent::BeginPlay()
{
	Super::BeginPlay();

	if (IsBackendAsync())
	{
		// 异步后端由 UMoverComponent::FlushMontageStates 统一同步所有端蒙太奇，
		// 移除 UCharacterMoverComponent::OnMoverPostFinalize 避免重复调用 Montage_Play 打断蒙太奇。
		OnPostFinalize.Remove(this, FName(TEXT("OnMoverPostFinalize")));
	}
}

bool UYanMoverComponent::PrepareMovementConfiguration()
{
	check(IsInGameThread());
	if (bMovementConfigurationReady || bMovementConfigurationRejected)
	{
		return bMovementConfigurationReady;
	}
	const UModularPawnComponent* PawnComponent = GetOwner() ? GetOwner()->FindComponentByClass<UModularPawnComponent>() : nullptr;
	if (PawnComponent)
	{
		const UModularPawnData* PawnData = PawnComponent->GetPawnData<UModularPawnData>();
		if (!PawnData)
		{
			return false;
		}
		TArray<const UPawnDataFragment_MoverSets*> Fragments;
		PawnData->FindFragments(Fragments);
		if (Fragments.Num() > 1)
		{
			UE_LOG(LogChaosMover, Error, TEXT("%s: PawnData 中只能配置一个 Mover Sets Fragment"), *GetNameSafe(GetOwner()));
			bMovementConfigurationRejected = true;
			return false;
		}
		if (!Fragments.IsEmpty())
		{
			return InstallMoverSets(*Fragments[0]);
		}
	}
	bMovementConfigurationReady = true;
	return true;
}

bool UYanMoverComponent::InstallMoverSets(const UPawnDataFragment_MoverSets& Configuration)
{
	check(IsInGameThread());
	if (bMovementConfigurationReady || bMovementConfigurationRejected)
	{
		return bMovementConfigurationReady && AppliedMoverConfiguration.Get() == &Configuration;
	}
	TArray<FText> Errors;
	if (!Configuration.ValidateConfiguration(Errors))
	{
		for (const FText& Error : Errors)
		{
			UE_LOG(LogChaosMover, Error, TEXT("%s: %s"), *GetNameSafe(GetOwner()), *Error.ToString());
		}
		bMovementConfigurationRejected = true;
		return false;
	}

	// 设置依赖来自合并后的配置，集合可以只调整父类已有模式的参数。
	TMap<FName, UBaseMovementMode*> EffectiveModes;
	for (const auto& Entry : MovementModes)
	{
		EffectiveModes.Add(Entry.Key, Entry.Value);
	}
	for (const UMoverSet* Set : Configuration.MoverSets)
	{
		for (const auto& Entry : Set->MovementModes)
		{
			EffectiveModes.Add(Entry.Key, Entry.Value);
		}
	}
	TSet<UClass*> RequiredSettingsClasses;
	const auto    CollectSettingsClasses = [&RequiredSettingsClasses](const auto* Feature)
	{
		if (Feature)
		{
			for (const TSubclassOf<UObject>& SettingsClass : Feature->SharedSettingsClasses)
			{
				RequiredSettingsClasses.Add(SettingsClass.Get());
			}
		}
	};
	for (const auto& Entry : EffectiveModes)
	{
		CollectSettingsClasses(Entry.Value);
		if (Entry.Value)
		{
			for (const UBaseMovementModeTransition* Transition : Entry.Value->Transitions)
			{
				CollectSettingsClasses(Transition);
			}
		}
	}
	for (const UBaseMovementModeTransition* Transition : Transitions)
	{
		CollectSettingsClasses(Transition);
	}
	for (const UMoverSet* Set : Configuration.MoverSets)
	{
		for (const UChaosMovementModeTransition* Transition : Set->GlobalTransitions)
		{
			CollectSettingsClasses(Transition);
		}
		for (const FMoverSetModeTransitions& Entry : Set->ModeTransitions)
		{
			UBaseMovementMode* const* TargetMode = EffectiveModes.Find(Entry.ModeName);
			if (!TargetMode || !IsValid(*TargetMode))
			{
				continue;
			}
			for (const UChaosMovementModeTransition* Transition : Entry.Transitions)
			{
				CollectSettingsClasses(Transition);
			}
		}
	}
	for (const UMoverSet* Set : Configuration.MoverSets)
	{
		for (const FMoverSetSharedSettings& Entry : Set->SharedSettings)
		{
			if (!RequiredSettingsClasses.Contains(Entry.SettingsClass.Get()))
			{
				UE_LOG(LogChaosMover, Error, TEXT("%s: Shared settings %s are not required by the combined movement configuration."), *GetNameSafe(GetOwner()), *GetNameSafe(Entry.SettingsClass.Get()));
				bMovementConfigurationRejected = true;
				return false;
			}
		}
	}

	for (const UMoverSet* Set : Configuration.MoverSets)
	{
		for (const auto& Entry : Set->MovementModes)
		{
			MovementModes.Add(Entry.Key, DuplicateObject<UChaosMovementMode>(Entry.Value, this));
		}
		for (const UChaosMovementModeTransition* Transition : Set->GlobalTransitions)
		{
			Transitions.Add(DuplicateObject<UChaosMovementModeTransition>(Transition, this));
		}
	}
	// 所有 Mode 安装完后再追加，允许引用后续集合提供的 Mode。
	for (const UMoverSet* Set : Configuration.MoverSets)
	{
		for (const FMoverSetModeTransitions& Entry : Set->ModeTransitions)
		{
			UBaseMovementMode* TargetMode = MovementModes.FindRef(Entry.ModeName);
			if (!IsValid(TargetMode))
			{
				continue;
			}
			for (const UChaosMovementModeTransition* Transition : Entry.Transitions)
			{
				TargetMode->Transitions.Add(DuplicateObject<UChaosMovementModeTransition>(Transition, TargetMode));
			}
		}
	}
	RefreshSharedSettings();
	for (const UMoverSet* Set : Configuration.MoverSets)
	{
		for (const FMoverSetSharedSettings& Entry : Set->SharedSettings)
		{
			UObject* Destination = FindSharedSettings_Mutable_BP(Entry.SettingsClass);
			check(Destination);
			UEngine::FCopyPropertiesForUnrelatedObjectsParams CopyParams;
			CopyParams.bDoDelta                 = false;
			CopyParams.bNotifyObjectReplacement = false;
			UEngine::CopyPropertiesForUnrelatedObjects(Entry.Settings, Destination, CopyParams);
		}
	}
	InstalledMoverSets          = Configuration.MoverSets;
	AppliedMoverConfiguration   = &Configuration;
	bMovementConfigurationReady = true;
	return true;
}

void UYanMoverComponent::GetDefaultInputAndState(FMoverInputCmdContext& OutInputCmd, FMoverSyncState& OutSyncState, FMoverAuxStateContext& OutAuxState) const
{
	Super::GetDefaultInputAndState(OutInputCmd, OutSyncState, OutAuxState);
	for (const UMoverSet* Set : InstalledMoverSets)
	{
		for (const FInstancedStruct& Entry : Set->InitialModifiers)
		{
			TSharedPtr<FMovementModifierBase> Modifier(Entry.Get<FMovementModifierBase>().Clone());
			Modifier->GenerateHandle();
			Modifier->StartSimTimeMs = -1.0;
			OutSyncState.MovementModifiers.QueueMovementModifier(MoveTemp(Modifier));
		}
	}
}
