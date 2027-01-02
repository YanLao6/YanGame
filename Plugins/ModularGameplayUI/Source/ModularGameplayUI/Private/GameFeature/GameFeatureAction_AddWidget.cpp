// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFeature/GameFeatureAction_AddWidget.h"

#include "Components/GameFrameworkComponentManager.h"
#include "CommonUIExtensions.h"
#include "Engine/GameInstance.h"
#include "GameFeature/GameFeatureAction_WorldActionBase.h"
#include "GameFeaturesSubsystemSettings.h"
#include "PrimaryGameLayout.h"
#include "UIExtensionSystem.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include "UI/ModularGameplayHUD.h"
#include "UI/ModularGameplayLayout.h"
#include "UI/ModularLayoutInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameFeatureAction_AddWidget)

DEFINE_LOG_CATEGORY_STATIC(LogModularGameplayUIAction, Log, All);

#define LOCTEXT_NAMESPACE "ModularGameplayFeatures"


void UGameFeatureAction_AddWidgets::OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context)
{
	Super::OnGameFeatureDeactivating(Context);

	if (FPerContextData* ActiveData = ContextData.Find(Context); ensure(ActiveData))
	{
		Reset(*ActiveData);
		ContextData.Remove(Context);
	}
}

#if WITH_EDITORONLY_DATA
void UGameFeatureAction_AddWidgets::AddAdditionalAssetBundleData(FAssetBundleData& AssetBundleData)
{
	for (const FModularGameplayHUDLayoutRequest& Entry : Layout)
	{
		if (!Entry.LayoutClass.IsNull())
		{
			AssetBundleData.AddBundleAsset(UGameFeaturesSubsystemSettings::LoadStateClient, Entry.LayoutClass.ToSoftObjectPath().GetAssetPath());
		}
	}

	for (const FModularGameplayHUDElementEntry& Entry : Widgets)
	{
		if (!Entry.WidgetClass.IsNull())
		{
			AssetBundleData.AddBundleAsset(UGameFeaturesSubsystemSettings::LoadStateClient, Entry.WidgetClass.ToSoftObjectPath().GetAssetPath());
		}
	}
}
#endif

#if WITH_EDITOR
EDataValidationResult UGameFeatureAction_AddWidgets::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);

	{
		int32 EntryIndex = 0;
		for (const FModularGameplayHUDLayoutRequest& Entry : Layout)
		{
			if (Entry.LayoutClass.IsNull())
			{
				Result = EDataValidationResult::Invalid;
				Context.AddError(FText::Format(LOCTEXT("LayoutHasNullClass", "Null LayoutClass at index {0} in Layout"), FText::AsNumber(EntryIndex)));
			}

			if (!Entry.LayerID.IsValid())
			{
				Result = EDataValidationResult::Invalid;
				Context.AddError(FText::Format(LOCTEXT("LayoutHasNoTag", "LayerID is not set at index {0} in Layout"), FText::AsNumber(EntryIndex)));
			}

			++EntryIndex;
		}
	}

	{
		int32 EntryIndex = 0;
		for (const FModularGameplayHUDElementEntry& Entry : Widgets)
		{
			if (Entry.WidgetClass.IsNull())
			{
				Result = EDataValidationResult::Invalid;
				Context.AddError(FText::Format(LOCTEXT("EntryHasNullClass", "Null WidgetClass at index {0} in Widgets"), FText::AsNumber(EntryIndex)));
			}

			if (!Entry.SlotID.IsValid())
			{
				Result = EDataValidationResult::Invalid;
				Context.AddError(FText::Format(LOCTEXT("EntryHasNoTag", "SlotID is not set at index {0} in Widgets"), FText::AsNumber(EntryIndex)));
			}
			++EntryIndex;
		}
	}

	return Result;
}
#endif

void UGameFeatureAction_AddWidgets::AddToWorld(const FWorldContext& WorldContext, const FGameFeatureStateChangeContext& ChangeContext)
{
	UWorld* World = WorldContext.World();
	UGameInstance* GameInstance = WorldContext.OwningGameInstance;
	FPerContextData& ActiveData = ContextData.FindOrAdd(ChangeContext);

	if ((GameInstance != nullptr) && (World != nullptr) && World->IsGameWorld())
	{
		if (UGameFrameworkComponentManager* ComponentManager = UGameInstance::GetSubsystem<UGameFrameworkComponentManager>(GameInstance))
		{
			TSoftClassPtr<AActor> HUDActorClass = AModularGameplayHUD::StaticClass();

			TSharedPtr<FComponentRequestHandle> ExtensionRequestHandle = ComponentManager->AddExtensionHandler(
				HUDActorClass,
				UGameFrameworkComponentManager::FExtensionHandlerDelegate::CreateUObject(this, &ThisClass::HandleActorExtension, ChangeContext));
			ActiveData.ComponentRequests.Add(ExtensionRequestHandle);
		}
		else
		{
			UE_LOGF(LogModularGameplayUIAction, Warning, "AddToWorld：GameInstance [%ls] 缺少 UGameFrameworkComponentManager，无法注册 HUD Widget 扩展。", *GetNameSafe(GameInstance));
		}
	}
}

void UGameFeatureAction_AddWidgets::Reset(FPerContextData& ActiveData)
{
	ActiveData.ComponentRequests.Empty();

	for (TPair<FObjectKey, FPerActorData>& Pair : ActiveData.ActorData)
	{
		CleanupActorData(Pair.Key, Pair.Value);
	}
	ActiveData.ActorData.Empty();
}

void UGameFeatureAction_AddWidgets::CleanupActorData(const FObjectKey& ActorKey, FPerActorData& ActorData)
{
	IModularLayoutInterface* LayoutInterface = Cast<IModularLayoutInterface>(ActorKey.ResolveObjectPtr());
	UModularGameplayLayout* CurrentLayout = LayoutInterface ? LayoutInterface->GetModularGameplayLayout() : nullptr;

	for (TWeakObjectPtr<UCommonActivatableWidget>& AddedLayout : ActorData.LayoutsAdded)
	{
		if (UCommonActivatableWidget* LayoutWidget = AddedLayout.Get())
		{
			if ((LayoutInterface != nullptr) && (CurrentLayout == LayoutWidget))
			{
				LayoutInterface->SetModularGameplayLayout(nullptr);
				CurrentLayout = nullptr;
			}

			UCommonUIExtensions::PopContentFromLayer(LayoutWidget);
			if (LayoutWidget->IsActivated())
			{
				LayoutWidget->DeactivateWidget();
			}
		}
	}
	ActorData.LayoutsAdded.Reset();

	for (FUIExtensionHandle& Handle : ActorData.ExtensionHandles)
	{
		Handle.Unregister();
	}
	ActorData.ExtensionHandles.Reset();
}

void UGameFeatureAction_AddWidgets::HandleActorExtension(AActor* Actor, FName EventName, FGameFeatureStateChangeContext ChangeContext)
{
	FPerContextData& ActiveData = ContextData.FindOrAdd(ChangeContext);
	if ((EventName == UGameFrameworkComponentManager::NAME_ExtensionRemoved) || (EventName == UGameFrameworkComponentManager::NAME_ReceiverRemoved))
	{
		RemoveWidgets(Actor, ActiveData);
	}
	else if ((EventName == UGameFrameworkComponentManager::NAME_ExtensionAdded) || (EventName == UGameFrameworkComponentManager::NAME_GameActorReady))
	{
		AddWidgets(Actor, ActiveData);
	}
}

void UGameFeatureAction_AddWidgets::AddWidgets(AActor* Actor, FPerContextData& ActiveData)
{
	AModularGameplayHUD* HUD = CastChecked<AModularGameplayHUD>(Actor);

	APlayerController* OwningPlayerController = HUD->GetOwningPlayerController();
	if (OwningPlayerController == nullptr)
	{
		UE_LOGF(LogModularGameplayUIAction, Verbose, "AddWidgets：HUD [%ls] 尚未绑定 OwningPlayerController，等待就绪事件。", *GetNameSafe(HUD));
		return;
	}

	ULocalPlayer* LocalPlayer = Cast<ULocalPlayer>(OwningPlayerController->Player);
	if (LocalPlayer == nullptr)
	{
		return;
	}

	if (ActiveData.ActorData.Contains(HUD))
	{
		UE_LOGF(LogModularGameplayUIAction, Verbose, "AddWidgets：HUD [%ls] 已完成注入，跳过重复执行。", *GetNameSafe(HUD));
		return;
	}

	UPrimaryGameLayout* RootLayout = nullptr;
	if (!Layout.IsEmpty())
	{
		RootLayout = UPrimaryGameLayout::GetPrimaryGameLayout(OwningPlayerController);
		if (RootLayout == nullptr)
		{
			UE_LOGF(LogModularGameplayUIAction, Warning, "AddWidgets：玩家 [%ls] 的 PrimaryGameLayout 尚未就绪或未配置 GameUIPolicy，暂无法推入 %d 个 Layout。", *GetNameSafe(LocalPlayer), Layout.Num());
			return;
		}
	}

	FPerActorData& ActorData = ActiveData.ActorData.Add(HUD);

	for (const FModularGameplayHUDLayoutRequest& Entry : Layout)
	{
		const TSubclassOf<UCommonActivatableWidget> ConcreteWidgetClass = Entry.LayoutClass.LoadSynchronous();
		if (ConcreteWidgetClass == nullptr)
		{
			UE_LOGF(LogModularGameplayUIAction, Warning, "AddWidgets：加载 LayoutClass [%ls] 失败（LayerID=%ls）。", *Entry.LayoutClass.ToString(), *Entry.LayerID.ToString());
			continue;
		}

		UCommonActivatableWidget* CreatedWidget = RootLayout->PushWidgetToLayerStack(Entry.LayerID, ConcreteWidgetClass);
		if (CreatedWidget == nullptr)
		{
			UE_LOGF(LogModularGameplayUIAction, Warning, "AddWidgets：向 Layer [%ls] 推入 Layout [%ls] 失败，请确认 PrimaryGameLayout 已注册该 Layer。", *Entry.LayerID.ToString(), *GetNameSafe(ConcreteWidgetClass));
			continue;
		}

		ActorData.LayoutsAdded.Add(CreatedWidget);

		if (UModularGameplayLayout* NewLayout = Cast<UModularGameplayLayout>(CreatedWidget))
		{
			if (IModularLayoutInterface* LayoutInterface = Cast<IModularLayoutInterface>(Actor))
			{
				LayoutInterface->SetModularGameplayLayout(NewLayout);
			}
		}
	}

	if (!Widgets.IsEmpty())
	{
		UUIExtensionSubsystem* ExtensionSubsystem = HUD->GetWorld() ? HUD->GetWorld()->GetSubsystem<UUIExtensionSubsystem>() : nullptr;
		if (ExtensionSubsystem == nullptr)
		{
			UE_LOGF(LogModularGameplayUIAction, Warning, "AddWidgets：World 缺少 UUIExtensionSubsystem，无法注册 %d 个 Widget 扩展。", Widgets.Num());
		}
		else
		{
			for (const FModularGameplayHUDElementEntry& Entry : Widgets)
			{
				UClass* ConcreteWidgetClass = Entry.WidgetClass.LoadSynchronous();
				if (ConcreteWidgetClass == nullptr)
				{
					UE_LOGF(LogModularGameplayUIAction, Warning, "AddWidgets：加载 WidgetClass [%ls] 失败（SlotID=%ls）。", *Entry.WidgetClass.ToString(), *Entry.SlotID.ToString());
					continue;
				}

				ActorData.ExtensionHandles.Add(ExtensionSubsystem->RegisterExtensionAsWidgetForContext(Entry.SlotID, LocalPlayer, ConcreteWidgetClass, -1));
			}
		}
	}

	if (ActorData.LayoutsAdded.IsEmpty() && ActorData.ExtensionHandles.IsEmpty())
	{
		ActiveData.ActorData.Remove(HUD);
	}
}

void UGameFeatureAction_AddWidgets::RemoveWidgets(AActor* Actor, FPerContextData& ActiveData)
{
	AModularGameplayHUD* HUD = CastChecked<AModularGameplayHUD>(Actor);

	// 仅当为目标 HUD Actor 注册的那份数据时才卸载；客户端可同时存在多个 HUD 实例
	if (FPerActorData* ActorData = ActiveData.ActorData.Find(HUD))
	{
		CleanupActorData(HUD, *ActorData);
		ActiveData.ActorData.Remove(HUD);
	}
}

#undef LOCTEXT_NAMESPACE
