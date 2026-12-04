<a id="game-feature-patterns-reference"></a>
# 游戏功能模式参考

游戏功能插件设置、自定义操作、组件注入、初始化状态的完整模板
组件和项目策略。所有 API 均根据 UE 5.8 头文件进行验证
`Engine/Plugins/Runtime/GameFeatures` 和 `Engine/Plugins/Runtime/ModularGameplay`（均为测试版
5.8）。示例类型使用 `AMy*` / `UMy*` / `FMy*` 约定和 `MYGAME_API` 导出宏。

---

<a id="gamefeature-uplugin-template"></a>
## GameFeature .uplugin 模板

该插件必须位于 `<Project>/Plugins/GameFeatures/<Name>/` 下。没有插件级别
`"Type"`键；文件夹加上`"ExplicitlyLoaded": true`使其成为游戏功能。

```json
{
	"FileVersion": 3,
	"Version": 1,
	"VersionName": "1.0",
	"FriendlyName": "My Feature",
	"Description": "Adds my gameplay feature",
	"Category": "Game Features",
	"CreatedBy": "",
	"CreatedByURL": "",
	"DocsURL": "",
	"SupportURL": "",
	"EnabledByDefault": false,
	"CanContainContent": true,
	"Installed": false,
	"ExplicitlyLoaded": true,
	"BuiltInInitialFeatureState": "Active",
	"Modules": [
		{
			"Name": "MyFeatureRuntime",
			"Type": "Runtime",
			"LoadingPhase": "Default"
		}
	],
	"Plugins": [
		{ "Name": "GameFeatures", "Enabled": true },
		{ "Name": "ModularGameplay", "Enabled": true }
	]
}
```

`BuiltInInitialFeatureState`接受`"Installed"`、`"Registered"`、`"Loaded"`或`"Active"`；任何
其他值会记录错误并回退到`Active`。 `Modules[].Type` 获取`ModuleHostType`
名称（`Runtime`、`RuntimeNoCommandlet`、`Editor`、`Developer`、`Program`、…）和
`Modules[].LoadingPhase` `ModuleLoadingPhase` 名称（`Default`、`PreDefault`、`PostConfigInit`、
`PostEngineInit`，……）。对于纯内容功能，完全省略 `Modules`。

运行时模块的`Build.cs`需要`GameFeatures`（公开重新导出`ModularGameplay`
和`DataRegistry`）：

```csharp
PublicDependencyModuleNames.AddRange(new string[]
{
    "Core", "CoreUObject", "Engine", "GameFeatures", "ModularGameplay", "GameplayTags"
});
```

---

<a id="custom-ugamefeatureaction"></a>
## [Code] 定制UGameFeatureAction

[Code] 动作实例在该功能适用的每个世界中共享，因此每个世界的状态必须是
由 `FObjectKey` 键入。 `FGameFeatureStateChangeContext::ShouldApplyToWorldContext` 过滤 PIE
世界。

```cpp
// MyGameFeatureAction_SpawnManagers.h
#pragma once

#include "GameFeatureAction.h"
#include "UObject/ObjectKey.h"
#include "MyGameFeatureAction_SpawnManagers.generated.h"

#define UE_API MYGAME_API

class AActor;
class UGameInstance;
struct FGameFeatureActivatingContext;
struct FGameFeatureDeactivatingContext;
struct FWorldContext;

UCLASS(MinimalAPI, meta = (DisplayName = "My Spawn Managers"))
class UMyGameFeatureAction_SpawnManagers : public UGameFeatureAction
{
    GENERATED_BODY()

public:
    UE_API virtual void OnGameFeatureActivating(FGameFeatureActivatingContext& Context) override;
    UE_API virtual void OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context) override;

    UPROPERTY(EditAnywhere, Category = "Spawn")
    TSubclassOf<AActor> ManagerClass;

private:
    void AddToWorld(const FWorldContext& WorldContext);
    void HandleGameInstanceStart(UGameInstance* GameInstance);

    TMap<FObjectKey, TArray<TWeakObjectPtr<AActor>>> SpawnedActorsPerWorld;
    FDelegateHandle GameInstanceStartHandle;
};

#undef UE_API
```

```cpp
// MyGameFeatureAction_SpawnManagers.cpp
#include "MyGameFeatureAction_SpawnManagers.h"
#include "GameFeaturesSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameFeatureAction_SpawnManagers)

void UMyGameFeatureAction_SpawnManagers::OnGameFeatureActivating(
    FGameFeatureActivatingContext& Context)
{
    // Worlds that already exist when the feature turns on
    for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
    {
        if (Context.ShouldApplyToWorldContext(WorldContext))
        {
            AddToWorld(WorldContext);
        }
    }

    // Worlds created afterwards (new PIE sessions, travel)
    GameInstanceStartHandle = FWorldDelegates::OnStartGameInstance.AddUObject(
        this, &UMyGameFeatureAction_SpawnManagers::HandleGameInstanceStart);
}

void UMyGameFeatureAction_SpawnManagers::OnGameFeatureDeactivating(
    FGameFeatureDeactivatingContext& Context)
{
    FWorldDelegates::OnStartGameInstance.Remove(GameInstanceStartHandle);
    GameInstanceStartHandle.Reset();

    for (TPair<FObjectKey, TArray<TWeakObjectPtr<AActor>>>& Pair : SpawnedActorsPerWorld)
    {
        for (TWeakObjectPtr<AActor>& ActorPtr : Pair.Value)
        {
            if (AActor* Actor = ActorPtr.Get())
            {
                Actor->Destroy();
            }
        }
    }
    SpawnedActorsPerWorld.Empty();
}

void UMyGameFeatureAction_SpawnManagers::AddToWorld(const FWorldContext& WorldContext)
{
    UWorld* World = WorldContext.World();
    if (!World || !World->IsGameWorld() || !ManagerClass)
    {
        return;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    if (AActor* Spawned = World->SpawnActor<AActor>(ManagerClass, FTransform::Identity, SpawnParams))
    {
        SpawnedActorsPerWorld.FindOrAdd(FObjectKey(World)).Add(Spawned);
    }
}

void UMyGameFeatureAction_SpawnManagers::HandleGameInstanceStart(UGameInstance* GameInstance)
{
    if (UWorld* World = GameInstance->GetWorld())
    {
        for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
        {
            if (WorldContext.World() == World)
            {
                AddToWorld(WorldContext);
                break;
            }
        }
    }
}
```

---

<a id="actor-receiver-setup"></a>
## [Code] Actor 接收器设置

```cpp
// MyModularCharacter.cpp
#include "MyModularCharacter.h"
#include "Components/GameFrameworkComponentManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyModularCharacter)

void AMyModularCharacter::BeginPlay()
{
    Super::BeginPlay();
    UGameFrameworkComponentManager::AddGameFrameworkComponentReceiver(this);
}

void AMyModularCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    UGameFrameworkComponentManager::RemoveGameFrameworkComponentReceiver(this);
    Super::EndPlay(EndPlayReason);
}
```

[Code] 在 `Super::EndPlay` 之前调用 `RemoveGameFrameworkComponentReceiver`，以便在
Actor仍然完全有效。静态助手转发到`AddReceiver(AActor*接收器，bool
bAddOnlyInGameWorlds = true)` and `RemoveReceiver(AActor* Receiver)` 在该Actor的管理器上。

---

<a id="component-requests-and-extension-handlers"></a>
## 组件请求和扩展处理程序

`AddComponentRequest`和`AddExtensionHandler`都返回`TSharedPtr<FComponentRequestHandle>`，
当请求被销毁时，它会删除该请求。 `TSharedPtr` 不是反射类型，所以这些
会员不携带`UPROPERTY()`。

```cpp
// MyGameFeatureAction_Inject.h (members)
TArray<TSharedPtr<FComponentRequestHandle>> ComponentRequests;
TArray<TSharedPtr<FComponentRequestHandle>> ExtensionHandles; // one per game instance
```

```cpp
// MyGameFeatureAction_Inject.cpp
#include "MyGameFeatureAction_Inject.h"
#include "Components/GameFrameworkComponentManager.h"
#include "GameFeaturesSubsystem.h"   // FGameFeatureActivatingContext / FGameFeatureDeactivatingContext
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MyCharacter.h"
#include "MyHealthComponent.h"
#include "MyInventoryComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameFeatureAction_Inject)

void UMyGameFeatureAction_Inject::OnGameFeatureActivating(
    FGameFeatureActivatingContext& Context)
{
    for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
    {
        if (!Context.ShouldApplyToWorldContext(WorldContext))
        {
            continue;
        }

        UGameInstance* GameInstance = WorldContext.OwningGameInstance;
        UGameFrameworkComponentManager* CompMgr =
            GameInstance ? GameInstance->GetSubsystem<UGameFrameworkComponentManager>() : nullptr;
        if (!CompMgr)
        {
            continue;
        }

        const TSoftClassPtr<AActor> ReceiverClass(AMyCharacter::StaticClass());

        ComponentRequests.Add(CompMgr->AddComponentRequest(ReceiverClass,
            UMyHealthComponent::StaticClass(),
            EGameFrameworkAddComponentFlags::AddUnique));

        ComponentRequests.Add(CompMgr->AddComponentRequest(ReceiverClass,
            UMyInventoryComponent::StaticClass(),
            EGameFrameworkAddComponentFlags::AddUnique));

        ExtensionHandles.Add(CompMgr->AddExtensionHandler(ReceiverClass,
            UGameFrameworkComponentManager::FExtensionHandlerDelegate::CreateUObject(
                this, &UMyGameFeatureAction_Inject::HandleActorExtension)));
    }
}

void UMyGameFeatureAction_Inject::HandleActorExtension(AActor* Actor, FName EventName)
{
    if (EventName == UGameFrameworkComponentManager::NAME_ReceiverAdded)
    {
        // Actor just registered — set up initial state
    }
    else if (EventName == UGameFrameworkComponentManager::NAME_GameActorReady)
    {
        // Default initialization finished — every injected component exists
    }
    else if (EventName == UGameFrameworkComponentManager::NAME_ReceiverRemoved)
    {
        // Actor unregistering — drop references to it
    }
}

void UMyGameFeatureAction_Inject::OnGameFeatureDeactivating(
    FGameFeatureDeactivatingContext& Context)
{
    // RAII: dropping the handles removes the requests and the injected components
    ComponentRequests.Empty();
    ExtensionHandles.Empty();
}
```

五个事件名称分别是`NAME_ReceiverAdded`、`NAME_ReceiverRemoved`、`NAME_ExtensionAdded`、
`NAME_ExtensionRemoved` 和 `NAME_GameActorReady`。发送定制的
`CompMgr->SendExtensionEvent(Receiver, EventName, bOnlyInGameWorlds)`。

---

<a id="init-state-component"></a>
## [Code] 初始状态组件

[Code] 在 `UPawnComponent` 上完整实现 `IGameFrameworkInitStateInterface`。标签变量
来自项目的原生游戏标签；参见`ue-gameplay-tags-messaging`。

```cpp
// MyModularComponent.h
#pragma once

#include "Components/GameFrameworkInitStateInterface.h"
#include "Components/PawnComponent.h"
#include "GameplayTagContainer.h"
#include "MyModularComponent.generated.h"

#define UE_API MYGAME_API

class UGameFrameworkComponentManager;
struct FActorInitStateChangedParams;

UCLASS(MinimalAPI)
class UMyModularComponent : public UPawnComponent,
    public IGameFrameworkInitStateInterface
{
    GENERATED_BODY()

public:
    virtual FName GetFeatureName() const override { return FName(TEXT("MyFeature")); }
    UE_API virtual bool CanChangeInitState(UGameFrameworkComponentManager* Manager, FGameplayTag CurrentState, FGameplayTag DesiredState) const override;
    UE_API virtual void HandleChangeInitState(UGameFrameworkComponentManager* Manager, FGameplayTag CurrentState, FGameplayTag DesiredState) override;
    UE_API virtual void CheckDefaultInitialization() override;
    UE_API virtual void OnActorInitStateChanged(const FActorInitStateChangedParams& Params) override;

    UE_API virtual void OnRegister() override;
    UE_API virtual void BeginPlay() override;
    UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};

#undef UE_API
```

```cpp
// MyModularComponent.cpp
#include "MyModularComponent.h"
#include "Components/GameFrameworkComponentManager.h"
#include "GameFramework/Pawn.h"
#include "MyGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyModularComponent)

void UMyModularComponent::OnRegister()
{
    Super::OnRegister();
    RegisterInitStateFeature();
}

void UMyModularComponent::BeginPlay()
{
    Super::BeginPlay();

    // Listen to every feature on this actor so dependencies can unblock us
    BindOnActorInitStateChanged(NAME_None, FGameplayTag(), /*bCallIfReached=*/ false);
    CheckDefaultInitialization();
}

void UMyModularComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    UnregisterInitStateFeature();
    Super::EndPlay(EndPlayReason);
}

bool UMyModularComponent::CanChangeInitState(UGameFrameworkComponentManager* Manager,
    FGameplayTag CurrentState, FGameplayTag DesiredState) const
{
    APawn* MyPawn = GetPawn<APawn>();

    if (!CurrentState.IsValid() && DesiredState == TAG_InitState_Spawned)
    {
        return MyPawn != nullptr;
    }
    if (CurrentState == TAG_InitState_Spawned && DesiredState == TAG_InitState_DataAvailable)
    {
        return MyPawn != nullptr && MyPawn->GetController() != nullptr;
    }
    if (CurrentState == TAG_InitState_DataAvailable && DesiredState == TAG_InitState_DataInitialized)
    {
        return Manager->HasFeatureReachedInitState(GetOwner(), FName(TEXT("MyOtherFeature")),
            TAG_InitState_DataAvailable);
    }
    if (CurrentState == TAG_InitState_DataInitialized && DesiredState == TAG_InitState_GameplayReady)
    {
        return true;
    }
    return false;
}

void UMyModularComponent::HandleChangeInitState(UGameFrameworkComponentManager* Manager,
    FGameplayTag CurrentState, FGameplayTag DesiredState)
{
    if (DesiredState == TAG_InitState_DataInitialized)
    {
        // Safe point to read other features' data on this actor
    }
}

void UMyModularComponent::CheckDefaultInitialization()
{
    // Give every other feature on this actor a chance to move first
    CheckDefaultInitializationForImplementers();

    static const TArray<FGameplayTag> StateChain = {
        TAG_InitState_Spawned,
        TAG_InitState_DataAvailable,
        TAG_InitState_DataInitialized,
        TAG_InitState_GameplayReady };

    ContinueInitStateChain(StateChain);
}

void UMyModularComponent::OnActorInitStateChanged(const FActorInitStateChangedParams& Params)
{
    if (Params.FeatureName != GetFeatureName())
    {
        CheckDefaultInitialization();
    }
}
```

[Code] 在任何 actor 生成之前，按注册顺序注册一次状态本身：

```cpp
void UMyInitStateSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    if (UGameFrameworkComponentManager* CompMgr =
        GetGameInstance()->GetSubsystem<UGameFrameworkComponentManager>())
    {
        CompMgr->RegisterInitState(TAG_InitState_Spawned, false, FGameplayTag());
        CompMgr->RegisterInitState(TAG_InitState_DataAvailable, false, TAG_InitState_Spawned);
        CompMgr->RegisterInitState(TAG_InitState_DataInitialized, false, TAG_InitState_DataAvailable);
        CompMgr->RegisterInitState(TAG_InitState_GameplayReady, false, TAG_InitState_DataInitialized);
    }
}
```

要等待接口外部的功能，请绑定管理器：

```cpp
FDelegateHandle InitStateHandle = CompMgr->RegisterAndCallForActorInitState(
    MyActor, FName(TEXT("MyOtherFeature")), TAG_InitState_DataInitialized,
    FActorInitStateChangedDelegate::CreateUObject(this, &UMyListener::HandleInitStateChanged),
    /*bCallImmediately=*/ true);

// void UMyListener::HandleInitStateChanged(const FActorInitStateChangedParams& Params)
// Params carries OwningActor, FeatureName, Implementer and FeatureState.

CompMgr->UnregisterActorInitStateDelegate(MyActor, InitStateHandle);
```

---

<a id="action-with-async-deactivation"></a>
## [Code] 异步停用的操作

[Code] `PauseDeactivationUntilComplete(FString InPauserTag)` 返回一个 `FSimpleDelegate`，它必须是
在游戏线程上、每条路径上执行，或者插件永远不会离开`Deactivating`。

```cpp
// MyGameFeatureAction_SaveProgress.h
#pragma once

#include "GameFeatureAction.h"
#include "MyGameFeatureAction_SaveProgress.generated.h"

#define UE_API MYGAME_API

class USaveGame;
struct FGameFeatureDeactivatingContext;

UCLASS(MinimalAPI, meta = (DisplayName = "My Save Progress On Deactivate"))
class UMyGameFeatureAction_SaveProgress : public UGameFeatureAction
{
    GENERATED_BODY()

public:
    UE_API virtual void OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context) override;

private:
    UPROPERTY()
    TObjectPtr<USaveGame> SaveGameObject;
};

#undef UE_API
```

```cpp
// MyGameFeatureAction_SaveProgress.cpp
#include "MyGameFeatureAction_SaveProgress.h"
#include "GameFeaturesSubsystem.h"
#include "GameFramework/SaveGame.h"
#include "Kismet/GameplayStatics.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameFeatureAction_SaveProgress)

void UMyGameFeatureAction_SaveProgress::OnGameFeatureDeactivating(
    FGameFeatureDeactivatingContext& Context)
{
    if (!SaveGameObject)
    {
        return;
    }

    FSimpleDelegate Resume = Context.PauseDeactivationUntilComplete(TEXT("MySaveProgress"));

    UGameplayStatics::AsyncSaveGameToSlot(SaveGameObject, TEXT("MyAutoSave"), 0,
        FAsyncSaveGameToSlotDelegate::CreateLambda(
            [Resume](const FString& SlotName, const int32 UserIndex, bool bSuccess)
            {
                UE_LOG(LogMyGame, Log, TEXT("Save to %s %s"), *SlotName,
                    bSuccess ? TEXT("succeeded") : TEXT("failed"));
                Resume.ExecuteIfBound();
            }));
}
```

`FAsyncSaveGameToSlotDelegate` 是 `DECLARE_DELEGATE_ThreeParams(..., const FString&, const int32,
布尔）`. For save-game details see `ue-serialization-savegames`。

---

<a id="project-policies-subclass"></a>
## [Code] 项目策略子类

```cpp
// MyGameFeaturesProjectPolicies.h
#pragma once

#include "GameFeaturesProjectPolicies.h"
#include "MyGameFeaturesProjectPolicies.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyGameFeaturesProjectPolicies : public UDefaultGameFeaturesProjectPolicies
{
    GENERATED_BODY()

public:
    UE_API virtual bool IsPluginAllowed(const FString& PluginURL, FString* OutReason) const override;
    UE_API virtual void GetGameFeatureLoadingMode(bool& bLoadClientData, bool& bLoadServerData) const override;
};

#undef UE_API
```

```cpp
// MyGameFeaturesProjectPolicies.cpp
#include "MyGameFeaturesProjectPolicies.h"
#include "Misc/CoreMisc.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyGameFeaturesProjectPolicies)

bool UMyGameFeaturesProjectPolicies::IsPluginAllowed(const FString& PluginURL,
    FString* OutReason) const
{
    if (PluginURL.Contains(TEXT("MyDebugTools")) && UE_BUILD_SHIPPING)
    {
        if (OutReason)
        {
            *OutReason = TEXT("Debug tools are disabled in shipping builds");
        }
        return false;
    }

    return Super::IsPluginAllowed(PluginURL, OutReason);
}

void UMyGameFeaturesProjectPolicies::GetGameFeatureLoadingMode(bool& bLoadClientData,
    bool& bLoadServerData) const
{
    bLoadClientData = !IsRunningDedicatedServer();
    bLoadServerData = true;
}
```

在 Project Settings → Game Features 中选择类，其中写道：

```ini
[/Script/GameFeatures.GameFeaturesSubsystemSettings]
GameFeaturesManagerClassName=/Script/MyGame.MyGameFeaturesProjectPolicies
```

该值是`FSoftClassPath`，因此它使用不带`U`前缀的类名。
`UDefaultGameFeaturesProjectPolicies`是引擎的后备实现；[Code] 从中衍生出
除非项目完全取代了启动行为，在这种情况下派生自
`UGameFeaturesProjectPolicies` 并自行实施`InitGameFeatureManager()`。

[Code] 其他值得覆盖的虚拟：`ShouldReadPluginDetails(const FString& PluginDescriptorFilename)`
快速跳过描述符，`ShouldAllowMissingGameFeatureData(const FString& PluginName)`
没有 `UGameFeatureData`、`GetPreloadBundleStateForPlugin(const FString& PluginName)` 的插件
选择资产包，以及`IsLoadingStartupPlugins()`。
