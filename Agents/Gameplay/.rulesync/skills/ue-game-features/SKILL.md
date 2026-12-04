---
name: ue-game-features
description: >-
  用于 YanGame 的 GameFeature 插件、[DataAsset]
  UGameFeatureData、ModularExperienceDefinition 与模块化组件的配置、激活和排错，包括[DataAsset]
  功能插件内 Experience 的 PrimaryAssetTypesToScan。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.1.0
    engine: '5.8'
---
<a id="ue-game-features-and-modular-gameplay"></a>
# UE 游戏功能和模块化游戏玩法

目标引擎：**UE 5.8**。引擎 API 以当前源码为准；YanGame 的 Experience 以 `ModularGameplayExperiences` 模块和项目配置为准。

游戏功能（5.8 中的测试版）将游戏玩法打包为 `Plugins/GameFeatures/` 下的独立插件。 `UGameFeaturesSubsystem`（`UEngineSubsystem`）通过状态机驱动每个插件；插件内的`UGameFeatureData`主要数据资产包含在注册、加载、激活和停用时运行的`UGameFeatureAction`对象的实例化列表。模块化游戏玩法（5.8 中的测试版）提供将组件注入选择加入的Actor的`UGameFrameworkComponentManager`（`UGameInstanceSubsystem`），以及`UGameFrameworkComponent`基础和初始化状态系统，该系统可以在独立加载的功能之间进行初始化。 Build.cs 模块：`GameFeatures` 和 `ModularGameplay`。 `GameFeatures`模块已经公开依赖于`ModularGameplay`和`DataRegistry`，因此仅消耗操作的代码需要单独的`GameFeatures`。

<a id="context"></a>
## 背景

先读适用的 `AGENTS.md`、`.agents/ue-project-context.md`（若存在）及目标 GameFeature 的 `.uplugin`、`UGameFeatureData` 和 Experience 资产配置。项目核心路径在 `Config/DefaultGame.ini`；功能插件内的 PrimaryAsset 扫描路径归该插件的 `UGameFeatureData` 所有。实际资产值须通过编辑器读取，不能由磁盘文件名推断。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 创建功能插件，`.uplugin` 键，文件夹布局，[DataAsset] `UGameFeatureData` | [插件布局和描述符](#plugin-layout-and-descriptor) |
| 在运行时激活或卸载功能，插件URLs，插件状态 | [插件状态和子系统](#plugin-states-and-the-subsystem) |
| [Code] 编写一个在功能打开或关闭时运行的操作 | [写一个UGameFeatureAction](#writing-a-ugamefeatureaction) |
| [DataAsset] 选择一个现成的动作而不是编写一个 | [引擎提供的操作](#engine-provided-actions) |
| [DataAsset] 从功能、扩展事件向Actor添加组件 | [组件注入](#component-injection) |
| [Code] 在单独加载的组件之间排序初始化 | [初始化状态系统](#init-state-system) |
| [Code] 为 Pawn/Controller/PlayerState/GameState 组件选择基类 | [模块化组件基类](#modular-component-bases) |
| [Code] 过滤哪些插件加载、客户端/服务器数据、状态观察器 | [项目策略和观察员](#project-policies-and-observers) |
| [DataAsset] YanGame Experience、ActionSet、AssetManager 扫描归属 | [references/experience-system.md](references/experience-system.md) |
| [Code] 完整模板：自定义操作、接收器设置、策略子类 | [references/game-feature-patterns.md](references/game-feature-patterns.md) |

<a id="plugin-layout-and-descriptor"></a>
## 插件布局和描述符

游戏功能插件是一个普通插件，位于`<Project>/Plugins/GameFeatures/`或`<AdditionalPluginDirectory>/GameFeatures/`下。 **该位置使其成为游戏功能插件** - `UGameFeaturesSubsystemSettings::IsValidGameFeaturePlugin` 与这些文件夹的描述符路径匹配。 `.uplugin` 架构中没有插件级 `"Type"` 键。

```
Plugins/GameFeatures/
├── MyFeature/
│   ├── MyFeature.uplugin
│   ├── Content/MyFeature.uasset        (UGameFeatureData, named after the plugin)
│   └── Source/MyFeatureRuntime/
└── MyFeatureRules/
    ├── MyFeatureRules.uplugin
    └── Content/MyFeatureRules.uasset
```

```json
{
	"FileVersion": 3,
	"Version": 1,
	"VersionName": "1.0",
	"FriendlyName": "My Feature",
	"Description": "Adds my gameplay feature",
	"Category": "Game Features",
	"CreatedBy": "",
	"CanContainContent": true,
	"ExplicitlyLoaded": true,
	"BuiltInInitialFeatureState": "Active",
	"Modules": [
		{ "Name": "MyFeatureRuntime", "Type": "Runtime", "LoadingPhase": "Default" }
	],
	"Plugins": [
		{ "Name": "GameFeatures", "Enabled": true },
		{ "Name": "ModularGameplay", "Enabled": true }
	]
}
```

| 关键|意义|
|---|---|
| `ExplicitlyLoaded` |插件管理器在启动时不会挂载插件；该功能的状态机安装和卸载它。对于功能插件，始终为`true`。 |
| `CanContainContent` |插件附带一个 `Content/` 目录（`UGameFeatureData` 资产需要）。 |
| `BuiltInInitialFeatureState` |内置插件在启动时前进的程度：`"Installed"`、`"Registered"`、`"Loaded"` 或 `"Active"`。未知值会记录错误并回退到`Active`。 |
| `EnabledByDefault` |插件无需 `.uproject` 条目即可启用。 |
| `Modules[].Type` | `ModuleHostType`名称：`Runtime`、`RuntimeNoCommandlet`、`Editor`、`Developer`、`Program`、… |
| `Modules[].LoadingPhase` | `ModuleLoadingPhase`名称：`Default`、`PreDefault`、`PostConfigInit`、`PostEngineInit`、… |

纯内容功能插件完全省略`Modules`。添加模块就是添加一个`Build.cs`；参见`ue-module-build-system`。

<a id="ugamefeaturedata"></a>
### [DataAsset] UGameFeatureData

`UGameFeatureData : UPrimaryDataAsset` 是子系统为插件加载的资源。它的两个创作属性受到保护；通过访问器读取它们：

```cpp
const TArray<UGameFeatureAction*>& FeatureActions = FeatureData->GetActions();
const TArray<FPrimaryAssetTypeInfo>& ScanTypes = FeatureData->GetPrimaryAssetTypesToScan();
```

[DataAsset] `Actions` 是在资产中内联创建的 `UGameFeatureAction` 子类的 `Instanced` 数组。`PrimaryAssetTypesToScan` 在功能注册时向 AssetManager 添加插件资产扫描路径，并在注销时移除。[DataAsset] 插件内的 `ModularExperienceDefinition`、`ModularExperienceActionSet` 和 `ModularUserFacingExperienceDefinition` 应在该插件的 `UGameFeatureData` 配置，路径限定到该插件挂载点；不要为它们向项目级 `Config/DefaultGame.ini` 增加插件目录。项目核心资产仍保留项目级扫描配置。具体字段与注册时序见 [Experience 参考](references/experience-system.md)。

[DataAsset] 通常直接配置插件的 `UGameFeatureData` 资产；[Code] 只有确需自定义扫描或编辑器过滤行为时才考虑子类。先核对现有资产和引擎 API，避免为配置增写 C++。

<a id="plugin-states-and-the-subsystem"></a>
## 插件状态和子系统

目的地状态已完全排序；转换和错误状态位于它们之间。 `EGameFeaturePluginState` 是从 `GAME_FEATURE_PLUGIN_STATE_LIST` 宏生成的普通枚举。

| 目的地州 |意义|
|---|---|
| `Terminal` |状态机被删除之前的最终状态。 |
| `UnknownStatus` |仅知道URL。 |
| `StatusKnown` |已确认可用性（在磁盘上或捆绑包中）。 |
| `Uninstalled` |该插件的本地数据已被删除。 |
| `Installed` |文件位于本地存储中，未注册。 |
| `Registered` |发现并登记的资产；收到的操作`OnGameFeatureRegistering`。 |
| `Loaded` |插件代码和内容都在内存中，尚未影响游戏。 |
| `Active` |采取的行动；该功能会影响游戏。 |

显示在日志和`GetPluginState`结果中的转换状态包括`CheckingStatus`、`Downloading`、`Mounting`、`Registering`、`Loading`、`ActivatingDependencies`、`Activating`、 `Deactivating`、`Unloading`、`Unregistering`、`Unmounting`、`Releasing`、`Uninstalling`，以及匹配的 `Error*` 状态。

另外两个枚举：`EGameFeatureTargetState`（`Installed`、`Registered`、`Loaded`、`Active`）是您传递给`ChangeGameFeatureTargetState`的内容； `EBuiltInAutoState` (`Invalid`, `Installed`, `Registered`, `Loaded`, `Active`) 就是`BuiltInInitialFeatureState` 解析的内容。

<a id="driving-a-plugin-from-code"></a>
### 从代码驱动插件

```cpp
#include "GameFeaturesSubsystem.h"

void UMyFeatureManager::EnableMyFeature()
{
    UGameFeaturesSubsystem& GFS = UGameFeaturesSubsystem::Get();

    FString PluginURL;
    if (!GFS.GetPluginURLByName(TEXT("MyFeature"), PluginURL))
    {
        UE_LOG(LogMyGame, Error, TEXT("MyFeature is not a discovered game feature plugin"));
        return;
    }

    GFS.LoadAndActivateGameFeaturePlugin(PluginURL,
        FGameFeaturePluginLoadComplete::CreateUObject(this, &UMyFeatureManager::HandleFeatureLoaded));
}

void UMyFeatureManager::HandleFeatureLoaded(const UE::GameFeatures::FResult& Result)
{
    if (Result.HasError())
    {
        UE_LOG(LogMyGame, Error, TEXT("MyFeature failed: %s"), *Result.GetError());
    }
}
```

`GetPluginURLByName(FStringView PluginName, FString& OutPluginURL)` 是为内置插件构建 URL 的安全方法。静态构建器`UGameFeaturesSubsystem::GetPluginURL_FileProtocol(PluginDescriptorPath)`和`GetPluginURL_InstallBundleProtocol(PluginName, BundleName)`生成`file:`和`installbundle:`URLs（`EGameFeaturePluginProtocol::File`，`::InstallBundle`）。

| 致电 |效果|
|---|---|
| `LoadGameFeaturePlugin(URL, CompleteDelegate)` |前进至`Loaded`。 |
| `LoadAndActivateGameFeaturePlugin(URL, CompleteDelegate)` |前进至`Active`。 |
| `RegisterGameFeaturePlugin(URL, CompleteDelegate)` |前进至`Registered`。 |
| `ChangeGameFeatureTargetState(URL, EGameFeatureTargetState::Registered, CompleteDelegate)` |移动到任何目的地状态。 |
| `DeactivateGameFeaturePlugin(URL)` |回到`Loaded`。 |
| `UnloadGameFeaturePlugin(URL, /*bKeepRegistered=*/ false)` |返回到`Registered`或`Installed`。 |
| `TerminateGameFeaturePlugin(URL)` |摧毁国家机器。 |
| `CancelGameFeatureStateChange(URL)` |中止正在进行的转换。 |

上面的每个完成委托都是`FGameFeaturePluginChangeStateComplete`的别名，即`DECLARE_DELEGATE_OneParam(..., const UE::GameFeatures::FResult&)`。通过 `FMultipleGameFeaturePluginsLoaded`、`TDelegate<void(const TMap<FString, UE::GameFeatures::FResult>&)>` 进行`TConstArrayView<FString> PluginURLs` 报告的过载。

查询：`GetPluginState(URL)`、`IsGameFeaturePluginActive(URL, bCheckForActivating)`、`IsGameFeaturePluginActiveByName(PluginName, bCheckForActivating)`、`IsGameFeaturePluginRegistered(URL, bCheckForRegistering)`、`IsGameFeaturePluginLoaded(URL)`、`IsGameFeaturePluginInErrorState(URL)`、`GetActivePluginNames()`。

用于测试的控制台命令（`GameFeaturesSubsystem.cpp:583-661`，取插件名称或URL）：`ListGameFeaturePlugins [-activeonly] [-csv]`，`LoadGameFeaturePlugin`，`DeactivateGameFeaturePlugin`，`UnloadGameFeaturePlugin`，`ReleaseGameFeaturePlugin`，`CancelGameFeaturePlugin`， `TerminateGameFeaturePlugin`。 `LoadGameFeaturePlugin`控制台命令调用`LoadAndActivateGameFeaturePlugin`并且是`ECVF_Cheat`，与同名的C++函数不同，后者仅到达`Loaded`。

<a id="writing-a-ugamefeatureaction"></a>
## [Code] 写一个UGameFeatureAction

`UGameFeatureAction` 是`UCLASS(MinimalAPI, DefaultToInstanced, EditInlineNew, Abstract)` 派生自`UObject`。 [DataAsset] `DefaultToInstanced` 和 `EditInlineNew` 允许在 `Actions` 数组中内联创建实例。[Code] 可重写的虚拟，逐字：

```cpp
virtual void OnGameFeatureRegistering() {}
virtual void OnGameFeatureUnregistering() {}
virtual void OnGameFeatureLoading() {}
virtual void OnGameFeatureUnloading() {}
virtual void OnGameFeatureActivating(FGameFeatureActivatingContext& Context);
virtual void OnGameFeatureActivating() {}
virtual void OnGameFeatureActivated() {}
virtual void OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context) {}
```

[Code] 覆盖`OnGameFeatureActivating`的上下文版本；该版本的基本实现调用无参数版本，因此覆盖两者都会运行您的代码两次。 `IsDataValid` 是 `UObject` 覆盖，而不是 `UGameFeatureAction` 成员，并且仅供编辑器使用。

```cpp
// MyGameFeatureAction_GrantTag.h
#pragma once

#include "GameFeatureAction.h"
#include "GameplayTagContainer.h"
#include "MyGameFeatureAction_GrantTag.generated.h"

#define UE_API MYGAME_API

struct FGameFeatureActivatingContext;
struct FGameFeatureDeactivatingContext;
struct FWorldContext;

UCLASS(MinimalAPI, meta = (DisplayName = "My Grant Tag"))
class UMyGameFeatureAction_GrantTag : public UGameFeatureAction
{
    GENERATED_BODY()

public:
    UE_API virtual void OnGameFeatureActivating(FGameFeatureActivatingContext& Context) override;
    UE_API virtual void OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context) override;

#if WITH_EDITOR
    UE_API virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif

    UPROPERTY(EditAnywhere, Category = "Tags")
    FGameplayTag TagToGrant;

private:
    void ApplyToWorld(const FWorldContext& WorldContext);
};

#undef UE_API
```

[Code] 操作实例由该功能所应用的每个世界共享，因此切勿将每个世界的状态保留在裸成员中。通过 `FObjectKey` 过滤具有上下文和关键状态的世界：

```cpp
void UMyGameFeatureAction_GrantTag::OnGameFeatureActivating(FGameFeatureActivatingContext& Context)
{
    for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
    {
        if (Context.ShouldApplyToWorldContext(WorldContext))
        {
            ApplyToWorld(WorldContext);
        }
    }
}
```

`FGameFeatureActivatingContext`和`FGameFeatureDeactivatingContext`均源自`FGameFeatureStateChangeContext`，`FGameFeatureStateChangeContext`提供`ShouldApplyToWorldContext(const FWorldContext&)`、`ShouldApplyUsingOtherContext(const FGameFeatureStateChangeContext&)`和`SetRequiredWorldContextHandle(FName)`。

[Code] 需要异步工作的停用必须保持状态机打开。 `FGameFeatureDeactivatingContext::PauseDeactivationUntilComplete(FString InPauserTag)` 返回一个 `FSimpleDelegate`，您必须在游戏线程的每个路径上执行：

```cpp
void UMyGameFeatureAction_GrantTag::OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context)
{
    FSimpleDelegate Resume = Context.PauseDeactivationUntilComplete(TEXT("MyGrantTag_Cleanup"));
    StartAsyncCleanup(Resume);   // must call Resume.ExecuteIfBound() when finished
}
```

完整的模板，包括世界跟踪和 RAII 手柄模式，位于 [references/game-feature-patterns.md](references/game-feature-patterns.md) 中。

<a id="engine-provided-actions"></a>
## [DataAsset] 引擎提供的操作

| 行动|目的|
|---|---|
| [DataAsset] `UGameFeatureAction_AddComponents` |将 actor↔ 组件生成请求添加到 `UGameFrameworkComponentManager`。 |
| [DataAsset] `UGameFeatureAction_AddCheats` |为每个玩家添加作弊管理器扩展。 |
| [DataAsset] `UGameFeatureAction_AddActorFactory` |插件注册时注册一个 actor 工厂。 |
| [DataAsset] `UGameFeatureAction_AddChunkOverride` |将插件的资源烘焙到指定的块 id 中。 |
| [DataAsset] `UGameFeatureAction_AddWPContent` |将世界分区内容添加为内容包。 |
| [DataAsset] `UGameFeatureAction_AddWorldPartitionContent` |为插件添加世界分区内容。 |
| [DataAsset] `UGameFeatureAction_DataRegistry` |加载并初始化数据注册表列表。 |
| [DataAsset] `UGameFeatureAction_DataRegistrySource` |将源资产添加到现有数据注册表。 |
| `UGameFeatureAction_AudioActionBase` | `Abstract` 影响音频引擎的操作的基础。 |
| [DataAsset] `UIrisFilterGameFeatureAction` |创建Iris网络过滤器。 |

`UGameFeatureAction_AddComponents` 是最需要的功能之一。它保存`TArray<FGameFeatureComponentEntry> ComponentList`，每个`FGameFeatureComponentEntry`携带`TSoftClassPtr<AActor> ActorClass`（`meta=(AllowAbstract="True")`）、`TSoftClassPtr<UActorComponent> ComponentClass`、位域`uint8 bClientComponent:1`和`uint8 bServerComponent:1`以及`uint8 AdditionFlags` （`meta=(Bitmask, BitmaskEnum="/Script/ModularGameplay.EGameFrameworkAddComponentFlags")`）。

[DataAsset] 为各处所需的组件设置`bClientComponent`和`bServerComponent`，仅服务器用于权威的游戏逻辑，仅客户端用于化妆品。该操作为每个游戏实例保留一个`TSharedPtr<FComponentRequestHandle>`，并在停用时将其删除，从而删除注入的组件。

<a id="component-injection"></a>
## 组件注入

`UGameFrameworkComponentManager` 是 **`UGameInstanceSubsystem`**。从Actor那里得到：

```cpp
#include "Components/GameFrameworkComponentManager.h"

UGameFrameworkComponentManager* CompMgr = UGameFrameworkComponentManager::GetForActor(MyActor);
```

`GetForActor(const AActor* Actor, bool bOnlyGameWorlds = true)` 在游戏世界之外返回 null。 `GetGameInstance()->GetSubsystem<UGameFrameworkComponentManager>()` 也适用于手头有游戏实例的情况。

<a id="receivers"></a>
### [Code] 接收器

[Code] Actor 仅在注册自身后才接收注入的组件：

```cpp
void AMyCharacter::BeginPlay()
{
    Super::BeginPlay();
    UGameFrameworkComponentManager::AddGameFrameworkComponentReceiver(this);
}

void AMyCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    UGameFrameworkComponentManager::RemoveGameFrameworkComponentReceiver(this);
    Super::EndPlay(EndPlayReason);
}
```

静态助手解析 actor 的管理器并转发到 `AddReceiver(AActor* Receiver, bool bAddOnlyInGameWorlds = true)` 和 `RemoveReceiver(AActor* Receiver)`，您也可以直接在管理器上调用它们。

<a id="requests-and-extension-handlers"></a>
### 请求和扩展处理程序

```cpp
TSharedPtr<FComponentRequestHandle> RequestHandle = CompMgr->AddComponentRequest(
    TSoftClassPtr<AActor>(AMyCharacter::StaticClass()),
    UMyHealthComponent::StaticClass(),
    EGameFrameworkAddComponentFlags::AddUnique);
```

`FComponentRequestHandle` 是 RAII：只要注入持续就让它保持活动状态，并销毁它以删除请求及其创建的组件。它还公开了`IsValid()`，一旦拥有的经理离开，它就会返回 false。

| `EGameFrameworkAddComponentFlags` |价值|行为 |
|---|---|---|
| `None` | 0 |始终在接收器上创建组件。 |
| `AddUnique` | `0b00000001` |如果接收者已经具有该类的组件，则跳过。 |
| `AddIfNotChild` | `0b00000010` |如果请求的类是现有组件类的子类，则跳过。 |
| `UseAutoGeneratedName` | `0b00000100` |生成新名称而不是重复使用类名称。 |

扩展处理程序观察接收器而不是添加组件。该委托在管理器内部声明为`DECLARE_DELEGATE_TwoParams(FExtensionHandlerDelegate, AActor*, FName)`：

```cpp
ExtensionHandle = CompMgr->AddExtensionHandler(
    TSoftClassPtr<AActor>(AMyCharacter::StaticClass()),
    UGameFrameworkComponentManager::FExtensionHandlerDelegate::CreateUObject(
        this, &UMyFeatureManager::HandleActorExtension));
```

```cpp
void UMyFeatureManager::HandleActorExtension(AActor* Actor, FName EventName)
{
    if (EventName == UGameFrameworkComponentManager::NAME_GameActorReady)
    {
        // Actor has finished its default initialization
    }
}
```

五个`static FName`事件常量是`NAME_ReceiverAdded`、`NAME_ReceiverRemoved`、`NAME_ExtensionAdded`、`NAME_ExtensionRemoved`和`NAME_GameActorReady`。使用 `CompMgr->SendExtensionEvent(Receiver, EventName, bOnlyInGameWorlds)` 或静态 `UGameFrameworkComponentManager::SendGameFrameworkComponentExtensionEvent(Receiver, EventName, bOnlyInGameWorlds)` 发送您自己的内容。

<a id="init-state-system"></a>
## 初始化状态系统

当组件从不同的插件到达时，Init 状态解决了有序初始化问题。状态是在管理器上按顺序注册的`FGameplayTag`值；有关如何声明标签本身的信息，请参阅`ue-gameplay-tags-messaging`。

```cpp
CompMgr->RegisterInitState(TAG_InitState_Spawned, false, FGameplayTag());
CompMgr->RegisterInitState(TAG_InitState_DataAvailable, false, TAG_InitState_Spawned);
CompMgr->RegisterInitState(TAG_InitState_DataInitialized, false, TAG_InitState_DataAvailable);
CompMgr->RegisterInitState(TAG_InitState_GameplayReady, false, TAG_InitState_DataInitialized);
```

`RegisterInitState(FGameplayTag NewState, bool bAddBefore, FGameplayTag ExistingState)` 相对于现有状态插入，因此引擎没有提供固定的状态列表 - 项目拥有它。[Code] 注册一次状态，例如从`UGameInstanceSubsystem`或从项目的策略类。

| 经理来电 |使用 |
|---|---|
| `ChangeFeatureInitState(Actor, FeatureName, Implementer, FeatureState)` |推进一项功能；返回`bool`。 |
| `GetInitStateForFeature(Actor, FeatureName)` |当前状态标签。 |
| `HasFeatureReachedInitState(Actor, FeatureName, FeatureState)` |测试一项功能。 |
| `HaveAllFeaturesReachedInitState(Actor, RequiredState, ExcludingFeature)` |考验整个Actor。 |
| `IsInitStateAfterOrEqual(FeatureState, RelativeState)` |比较注册顺序中的两个标签。 |
| `GetImplementerForFeature(Actor, FeatureName, RequiredState)` |找到实现某个功能的对象。 |
| `RegisterAndCallForActorInitState(Actor, FeatureName, RequiredState, Delegate, bCallImmediately)` |等待一位Actor；返回`FDelegateHandle`。 |
| `RegisterAndCallForClassInitState(ActorClass, FeatureName, RequiredState, Delegate, bCallImmediately)` |侍候一个班的每一个Actor；返回`FDelegateHandle`。 |
| `UnregisterActorInitStateDelegate(Actor, Handle)` / `UnregisterClassInitStateDelegate(ActorClass, Handle)` |删除本机绑定（需要 `FDelegateHandle&`）。 |

本机委托是`DECLARE_DELEGATE_OneParam(FActorInitStateChangedDelegate, const FActorInitStateChangedParams&)`。 `FActorInitStateChangedParams` 是 `USTRUCT` 与 `OwningActor`、`FeatureName`、`Implementer` 和 `FeatureState`。

<a id="igameframeworkinitstateinterface"></a>
### [Code] IGameFrameworkInitStateInterface

[Code] 在组件上实施`IGameFrameworkInitStateInterface`（UINTERFACE`UGameFrameworkInitStateInterface`、`NotBlueprintable`）以获得标准进度。值得重写的虚拟值，从标题中逐字逐句：

```cpp
virtual FName GetFeatureName() const { return NAME_None; }
virtual bool CanChangeInitState(UGameFrameworkComponentManager* Manager, FGameplayTag CurrentState, FGameplayTag DesiredState) const { return true; }
virtual void HandleChangeInitState(UGameFrameworkComponentManager* Manager, FGameplayTag CurrentState, FGameplayTag DesiredState) {}
virtual void CheckDefaultInitialization() {}
virtual void OnActorInitStateChanged(const FActorInitStateChangedParams& Params) {}
```

其余的你调用而不是覆盖：

| 致电 |效果|
|---|---|
| [Code] `RegisterInitStateFeature()` |向管理器注册此实施者（来自`OnRegister`的调用）。 |
| [Code] `UnregisterInitStateFeature()` |删除注册和绑定的委托（从`EndPlay`调用）。 |
| `BindOnActorInitStateChanged(FeatureName, RequiredState, bCallIfReached)` |绑定`OnActorInitStateChanged`，将句柄存储在`ActorInitStateChangedHandle`中。 |
| `TryToChangeInitState(DesiredState)` |运行`CanChangeInitState`，然后运行`HandleChangeInitState`，然后通知经理。 |
| `ContinueInitStateChain(const TArray<FGameplayTag>& InitStateChain)` |从当前状态开始遍历链条，每一步运行`CanChangeInitState`和`HandleChangeInitState`并通知管理者；返回达到的最远状态。 |
| `CheckDefaultInitializationForImplementers()` |对同一Actor的所有其他功能调用`CheckDefaultInitialization`。 |
| `HasReachedInitState(DesiredState)` / `GetInitState()` |通过管理器查询该功能的状态。 |

[Code] `CheckDefaultInitialization`覆盖通常会调用`CheckDefaultInitializationForImplementers()`，然后使用项目的有序标签列表调用`ContinueInitStateChain`；完整的组件实现位于[references/game-feature-patterns.md](references/game-feature-patterns.md)。

<a id="modular-component-bases"></a>
## [Code] 模块化组件基类

| 基类|业主期待|类型化访问器 |
|---|---|---|
| [Code] `UGameFrameworkComponent` |任何 `AActor` | `GetGameInstance<T>()`、`GetGameInstanceChecked<T>()`、`HasAuthority()` |
| [Code] `UPawnComponent` | `APawn` | `GetPawn<T>()`、`GetPawnChecked<T>()`、`GetPlayerState<T>()`、`GetController<T>()` |
| [Code] `UControllerComponent` | `AController` | `GetController<T>()`、`GetControllerChecked<T>()`、`GetPawn<T>()`、`GetViewTarget<T>()`、`GetPawnOrViewTarget<T>()`、`GetPlayerState<T>()`、`GetPlayer<T>()` |
| [Code] `UPlayerStateComponent` | `APlayerState` | `GetPlayerState<T>()`、`GetPlayerStateChecked<T>()` |
| [Code] `UGameStateComponent` | `AGameStateBase` | `GetGameState<T>()`、`GetGameStateChecked<T>()`、`GetGameMode<T>()` |

所有五个人都住在`ModularGameplay`下的`#include "Components/<Name>.h"`。 `UGameFrameworkComponent` 源自`UActorComponent`，是`Blueprintable, BlueprintType`。[Code] 对于注入的组件，优先使用这些而不是原始的`UActorComponent`：访问器根据所有者类型进行`static_assert`检查，并且初始化状态接口是围绕它们设计的。

<a id="project-policies-and-observers"></a>
## [Code] 项目策略和观察员

`UGameFeaturesProjectPolicies` 决定可以加载哪些插件以及每种构建类型加载哪些数据。在项目设置中选择子类，里面写着：

```ini
[/Script/GameFeatures.GameFeaturesSubsystemSettings]
GameFeaturesManagerClassName=/Script/MyGame.MyGameFeaturesProjectPolicies
```

[Code] 有用的虚拟：`InitGameFeatureManager()`、`ShutdownGameFeatureManager()`、`IsPluginAllowed(const FString& PluginURL, FString* OutReason) const`、`GetGameFeatureLoadingMode(bool& bLoadClientData, bool& bLoadServerData) const`、`ShouldReadPluginDetails(const FString& PluginDescriptorFilename) const`、`GetPreloadBundleStateForPlugin(const FString& PluginName) const`、`IsLoadingStartupPlugins() const`。 `UDefaultGameFeaturesProjectPolicies` 是后备实现。子类模板位于[references/game-feature-patterns.md](references/game-feature-patterns.md)。

`UGameFeaturesSubsystemSettings::LoadStateClient`和`::LoadStateServer`是用于客户端/服务器资产过滤的`FName`捆绑状态；设置类还包含`EnabledPlugins`、`DisabledPlugins`和`AdditionalPluginMetadataKeys`。

[Code] 对于与某一功能的数据资产无关的横切反应，实现 `IGameFeatureStateChangeObserver` 并注册它：

```cpp
UGameFeaturesSubsystem::Get().AddObserver(MyObserver,
    UGameFeaturesSubsystem::EObserverPluginStateUpdateMode::CurrentAndFuture);
```

`EObserverPluginStateUpdateMode`为`FutureOnly`或`CurrentAndFuture`；后者在添加时重播当前插件状态，并且当项目有许多插件时成本高昂。用`RemoveObserver(MyObserver)`删除。观察者钩子包括`OnGameFeatureRegistering(const UGameFeatureData*, const FString& PluginName, const FString& PluginURL)`、`OnGameFeatureLoading(const UGameFeatureData*, const FString& PluginURL)`、`OnGameFeatureActivating(const UGameFeatureData*, const FString& PluginURL)`、`OnGameFeatureDeactivating(const UGameFeatureData*, FGameFeatureDeactivatingContext& Context, const FString& PluginURL)`以及下载和安装钩子。[DataAsset] 每当涉及数据时，首选在功能的数据资产上使用`UGameFeatureAction`。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `"Type": "GameFeature"` 在 `.uplugin` |将插件放在`Plugins/GameFeatures/`下并设置`"ExplicitlyLoaded": true`| `PluginDescriptor.cs` 中没有插件级 `Type` 键 |
| `"BuiltInAutoRegister"` / `"BuiltInAutoLoad"` / `"BuiltInAutoActivate"` | `"BuiltInInitialFeatureState"` | `GameFeaturesSubsystem.cpp:5079-5090` 中的旧版回退 |
| `AddObserver(Observer)` | `AddObserver(Observer, EObserverPluginStateUpdateMode::CurrentAndFuture)` | `UE_DEPRECATED(5.7)` 于 `GameFeaturesSubsystem.h:488` |
| [Code] `IsPluginAllowed(PluginURL)` | `IsPluginAllowed(PluginURL, OutReason)` | `UE_DEPRECATED(5.6)` 于 `GameFeaturesProjectPolicies.h:102` |
| [Code] `GetStreamingAssetInstallBundles(PluginURL)` | `GetStreamingAssetInstallModes(PluginURL, InstallBundleNames)` | `UE_DEPRECATED(5.6)` 于 `GameFeaturesProjectPolicies.h:154` |
| `FInstallBundlePluginProtocolOptions::ReleaseInstallBundleFlags` |没什么——发布标志在内部应用| `UE_DEPRECATED(5.6)` 于 `GameFeaturesSubsystem.h:409` |
| 基于`FString`的插件详细信息(`FPluginString`) |设置`UE_GAME_FEATURE_PLUGIN_DETAILS_USE_UTF8_STRING=1`并使用UTF8表格| `UE_DEPRECATED(5.8)` 于 `GameFeaturesSubsystem.h:258` |
| [Code] 不带参数覆盖 `OnGameFeatureActivating()` |覆盖`OnGameFeatureActivating(FGameFeatureActivatingContext& Context)`| `GameFeatureAction.h:38-39` 中的“旧式激活函数”|
| `GetGameFeaturePluginState(URL)` | `GetPluginState(URL)` |不是引擎功能；真正的电话是在`GameFeaturesSubsystem.h:731` |
| `UGameFeatureData::Actions`直接触摸| `GetActions()` | `Actions` 在`GameFeatureData.h:120` 中受到保护；吸气剂`:102` |
| 将样例项目的 Experience 类名当成 YanGame 类型 | 使用项目的 `UModularExperienceDefinition`、`UModularExperienceComponent` 和 [Experience 参考](references/experience-system.md) | `Plugins/ModularGameplayExperiences/Source` |

<a id="common-mistakes"></a>
## 常见错误

**发明一个插件`Type`：**一个`.uplugin`没有插件级别的`Type`密钥，因此`"Type": "GameFeature"`被默默地忽略，插件永远不会成为一个功能；将其放在`Plugins/GameFeatures/`下并设置`"ExplicitlyLoaded": true`。

[Code] **永远不要注册接收者：**组件仅被注入到已注册的Actor中，并且当您忘记时不会记录任何内容。

```cpp
// WRONG — no components are ever added
void AMyCharacter::BeginPlay() { Super::BeginPlay(); }
// RIGHT
void AMyCharacter::BeginPlay()
{
    Super::BeginPlay();
    UGameFrameworkComponentManager::AddGameFrameworkComponentReceiver(this);
}
```

**丢弃 `FComponentRequestHandle`:** 该句柄是 RAII，因此丢弃它会立即删除请求。

```cpp
// WRONG — the temporary destructs at the end of the statement
CompMgr->AddComponentRequest(ActorClass, UMyHealthComponent::StaticClass(), AdditionFlags);
// RIGHT — store it for the lifetime of the injection
RequestHandle = CompMgr->AddComponentRequest(ActorClass, UMyHealthComponent::StaticClass(), AdditionFlags);
```

**获取组件管理器作为引擎子系统：**它是一个`UGameInstanceSubsystem`，因此`GEngine->GetEngineSubsystem<UGameFrameworkComponentManager>()`返回null；使用`UGameFrameworkComponentManager::GetForActor(MyActor)`。

[Code] **不恢复暂停的停用：**如果调用`PauseDeactivationUntilComplete`并且返回的`FSimpleDelegate`从未执行，则插件将永远保留在`Deactivating`；在每条路径上执行它，包括失败。

[Code] **`BeginPlay`中的跨组件设置：**由其他功能注入的组件可能尚不存在。

```cpp
// WRONG — the other component may be added later
void UMyModularComponent::BeginPlay()
{
    Super::BeginPlay();
    GetOwner()->FindComponentByClass<UMyOtherComponent>()->Configure();
}
// RIGHT — react once the shared state is reached
void UMyModularComponent::HandleChangeInitState(UGameFrameworkComponentManager* Manager, FGameplayTag CurrentState, FGameplayTag DesiredState)
{
    if (DesiredState == TAG_InitState_DataInitialized)
    {
        GetOwner()->FindComponentByClass<UMyOtherComponent>()->Configure();
    }
}
```

[Code] **覆盖两个`OnGameFeatureActivating`重载：**基本上下文版本调用无参数版本，因此激活代码运行两次；仅覆盖上下文版本。

**把功能插件的 Experience 路径放进全局扫描：** 项目核心 Experience 可以放在项目级 AssetManager 配置；[DataAsset] 功能插件自己的扫描路径应在同名 `UGameFeatureData.PrimaryAssetTypesToScan`。先核对资产类型、基类、蓝图类标志和插件挂载路径，再验证 PrimaryAssetId 能否解析。

<a id="related-skills"></a>
## 相关技能

- `ue-gameplay-tags-messaging` — 声明用作初始化状态、标记容器和查询的 `FGameplayTag` 值
- `ue-module-build-system` — 插件和模块布局、`Build.cs` 依赖项、加载阶段
- `ue-actor-component-architecture` — 组件创建、注册、附件和勾选
- `ue-gameplay-abilities` — 从功能组件中授予能力和属性集
- `ue-data-assets-tables` — 主要数据资产、Asset Manager 扫描和资产包
- `ue-input-system` — 增强输入映射上下文功能添加和删除
- `ue-gameplay-framework` — GameMode、GameState、PlayerController 和 PlayerState 生命周期
- `ue-world-level-streaming` — 由功能添加的世界分区内容包和数据层
