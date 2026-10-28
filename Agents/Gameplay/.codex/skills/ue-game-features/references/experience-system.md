<a id="experience-system-reference"></a>
# 体验系统参考

> **Lyra 样本，而非引擎。** “体验系统”是 Epic Lyra 中实现的一种模式
> 示例项目。 `ULyraExperienceDefinition`、`ULyraExperienceManagerComponent`、
> `ULyraPawnData` 和 Lyra 自己的动作子类（例如
> `UGameFeatureAction_AddInputContextMapping`) **仅存在于 Lyra**，不存在于任何 UE 5.8 引擎中
> 头文件。不要`#include`它们，不要从没有复制它们的项目中引用它们，
> 并且不要告诉用户他们随引擎一起发货。下面的所有内容都是类的模板
> **你在自己的模块中编写**，这里命名为`UMy*`。

该模式所基于的引擎部件，都是真实的 UE 5.8 API：

| 发动机类型 |模块|角色 |
|---|---|---|
| `UGameFeaturesSubsystem` | `GameFeatures` |加载、激活和停用功能插件。 |
| `UGameFeatureData` | `GameFeatures` |每个插件的数据资产保存操作列表。 |
| `UGameFeatureAction` | `GameFeatures` |激活/停用工作的基类。 |
| `UGameFrameworkComponentManager` | `ModularGameplay` |将组件注入到已注册的Actor中。 |
| `UGameStateComponent` | `ModularGameplay` |位于 `AGameStateBase` 上的组件的基础。 |
| `UPrimaryDataAsset`、`UAssetManager` | `Engine` |主要资源定义和异步加载。 |

`GameFeatures`和`ModularGameplay`都是5.8中的Beta版。

---

<a id="why-compose-a-game-mode-from-features"></a>
## 为什么要根据功能来构建游戏模式

每个游戏类型的单一`AGameMode`子类会复制共享系统。相反，定义一个
每个模式的轻量级主要数据资产列出了要激活的游戏功能插件，并让
每个插件都有自己的组件、输入、功能和UI。

```
B_MyDeathmatch (UMyExperienceDefinition)
├── GameFeaturesToEnable:
│   ├── "MyShooterCore"      → health, weapons, HUD, hit detection
│   ├── "MyDeathmatchRules"  → score tracking, kill feed, respawn timer
│   └── "MyTeamSystem"       → team assignment, team colors, team HUD
├── Actions:
│   └── UGameFeatureAction_AddComponents: UMyScoreComponent → AGameStateBase
└── DefaultPawnData: BP_MyShooterCharacter
```

切换到另一种模式会用不同的规则插件替换`MyDeathmatchRules`，同时保留
共享的。 （Lyra 以 `ULyraExperienceDefinition` 的名义表达了同样的想法，
`B_ShooterCore` 等等 — Lyra 样本，不是引擎。）

---

<a id="experience-definition-asset"></a>
## 体验定义资产

`UGameFeatureAction` 是一个引擎类，因此体验资产可以携带运行的操作列表
无需专用插件。 `GameFeaturesToEnable` 保存插件**名称**；经理解决了每个问题
在加载之前将其与 `UGameFeaturesSubsystem::GetPluginURLByName` 一对一转换为 URL。

```cpp
// MyExperienceDefinition.h
#pragma once

#include "Engine/DataAsset.h"
#include "MyExperienceDefinition.generated.h"

class UGameFeatureAction;
class UMyPawnData;

UCLASS(BlueprintType, Const)
class MYGAME_API UMyExperienceDefinition : public UPrimaryDataAsset
{
    GENERATED_BODY()

public:
    /** Names of the Game Feature plugins this experience turns on */
    UPROPERTY(EditDefaultsOnly, Category = "Experience")
    TArray<FString> GameFeaturesToEnable;

    /** Actions run directly for this experience, without a dedicated plugin */
    UPROPERTY(EditDefaultsOnly, Instanced, Category = "Experience")
    TArray<TObjectPtr<UGameFeatureAction>> Actions;

    /** Pawn configuration this experience hands to the GameMode */
    UPROPERTY(EditDefaultsOnly, Category = "Experience")
    TObjectPtr<const UMyPawnData> DefaultPawnData;

    virtual FPrimaryAssetId GetPrimaryAssetId() const override;
};
```

```cpp
// MyExperienceDefinition.cpp
#include "MyExperienceDefinition.h"

FPrimaryAssetId UMyExperienceDefinition::GetPrimaryAssetId() const
{
    return FPrimaryAssetId(FPrimaryAssetType(TEXT("MyExperience")), GetFName());
}
```

在项目设置 → 资产管理器中将 `MyExperience` 注册为主要资产类型，或通过
当体验存在于功能插件中时，`UGameFeatureData` 的`PrimaryAssetTypesToScan`。
参见`ue-data-assets-tables`。

---

<a id="experience-manager-component"></a>
## 体验管理器组件

游戏状态上的`UGameStateComponent`（引擎类，`ModularGameplay`）是自然所有者：
游戏状态存在于服务器和客户端上。该组件复制所选的体验，并且
当货物到达时，双方都运行相同的装载流程。

```cpp
// MyExperienceManagerComponent.h
#pragma once

#include "Components/GameStateComponent.h"
#include "MyExperienceManagerComponent.generated.h"

class UMyExperienceDefinition;
namespace UE::GameFeatures { struct FResult; }

DECLARE_MULTICAST_DELEGATE_OneParam(FMyOnExperienceLoaded, const UMyExperienceDefinition*);

UCLASS()
class MYGAME_API UMyExperienceManagerComponent : public UGameStateComponent
{
    GENERATED_BODY()

public:
    UMyExperienceManagerComponent(const FObjectInitializer& ObjectInitializer);

    /** Server only: called from the GameMode once the experience id is known */
    void SetCurrentExperience(FPrimaryAssetId ExperienceId);

    bool IsExperienceLoaded() const { return bExperienceLoaded; }

    const UMyExperienceDefinition* GetCurrentExperience() const { return CurrentExperience; }

    /** Fires immediately when the experience is already loaded, otherwise on load */
    void CallOrRegister_OnExperienceLoaded(FMyOnExperienceLoaded::FDelegate&& Delegate);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void OnExperienceAssetLoaded();
    void StartExperienceLoad();
    void OnGameFeaturePluginLoadComplete(const UE::GameFeatures::FResult& Result);
    void BroadcastExperienceLoaded();

    UFUNCTION()
    void OnRep_CurrentExperience();

    UPROPERTY(ReplicatedUsing = OnRep_CurrentExperience)
    TObjectPtr<const UMyExperienceDefinition> CurrentExperience;

    FMyOnExperienceLoaded OnExperienceLoaded;
    FPrimaryAssetId PendingExperienceId;
    int32 NumFeaturePluginsLoading = 0;
    bool bExperienceLoaded = false;
};
```

---

<a id="loading-flow"></a>
## 加载流程

```cpp
// MyExperienceManagerComponent.cpp
#include "MyExperienceManagerComponent.h"
#include "MyExperienceDefinition.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "GameFeatureAction.h"
#include "GameFeaturesSubsystem.h"
#include "Net/UnrealNetwork.h"

UMyExperienceManagerComponent::UMyExperienceManagerComponent(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    SetIsReplicatedByDefault(true);
}

void UMyExperienceManagerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UMyExperienceManagerComponent, CurrentExperience);
}

void UMyExperienceManagerComponent::SetCurrentExperience(FPrimaryAssetId ExperienceId)
{
    PendingExperienceId = ExperienceId;

    UAssetManager::Get().LoadPrimaryAsset(ExperienceId, TArray<FName>(),
        FStreamableDelegate::CreateUObject(
            this, &UMyExperienceManagerComponent::OnExperienceAssetLoaded));
}

void UMyExperienceManagerComponent::OnExperienceAssetLoaded()
{
    CurrentExperience = Cast<UMyExperienceDefinition>(
        UAssetManager::Get().GetPrimaryAssetObject(PendingExperienceId));
    if (!CurrentExperience)
    {
        UE_LOG(LogMyGame, Error, TEXT("Experience asset failed to load"));
        return;
    }

    // Setting CurrentExperience replicates it; clients continue in OnRep_CurrentExperience.
    StartExperienceLoad();
}

void UMyExperienceManagerComponent::OnRep_CurrentExperience()
{
    if (CurrentExperience)
    {
        StartExperienceLoad();
    }
}

void UMyExperienceManagerComponent::StartExperienceLoad()
{
    UGameFeaturesSubsystem& GFS = UGameFeaturesSubsystem::Get();
    NumFeaturePluginsLoading = CurrentExperience->GameFeaturesToEnable.Num();

    if (NumFeaturePluginsLoading == 0)
    {
        BroadcastExperienceLoaded();
        return;
    }

    for (const FString& PluginName : CurrentExperience->GameFeaturesToEnable)
    {
        FString PluginURL;
        if (!GFS.GetPluginURLByName(PluginName, PluginURL))
        {
            UE_LOG(LogMyGame, Error, TEXT("Unknown game feature plugin %s"), *PluginName);
            --NumFeaturePluginsLoading;
            continue;
        }

        GFS.LoadAndActivateGameFeaturePlugin(PluginURL,
            FGameFeaturePluginLoadComplete::CreateUObject(
                this, &UMyExperienceManagerComponent::OnGameFeaturePluginLoadComplete));
    }

    if (NumFeaturePluginsLoading == 0)
    {
        BroadcastExperienceLoaded();
    }
}

void UMyExperienceManagerComponent::OnGameFeaturePluginLoadComplete(
    const UE::GameFeatures::FResult& Result)
{
    if (Result.HasError())
    {
        UE_LOG(LogMyGame, Error, TEXT("Feature plugin failed: %s"), *Result.GetError());
    }

    --NumFeaturePluginsLoading;
    if (NumFeaturePluginsLoading == 0)
    {
        BroadcastExperienceLoaded();
    }
}

void UMyExperienceManagerComponent::BroadcastExperienceLoaded()
{
    // Run the experience's own actions, limited to this world so other PIE instances are untouched.
    FGameFeatureActivatingContext Context;
    if (const FWorldContext* WorldContext = GEngine->GetWorldContextFromWorld(GetWorld()))
    {
        Context.SetRequiredWorldContextHandle(WorldContext->ContextHandle);
    }
    for (UGameFeatureAction* Action : CurrentExperience->Actions)
    {
        if (Action)
        {
            Action->OnGameFeatureRegistering();
            Action->OnGameFeatureLoading();
            Action->OnGameFeatureActivating(Context);
        }
    }

    bExperienceLoaded = true;
    OnExperienceLoaded.Broadcast(CurrentExperience);
    OnExperienceLoaded.Clear();
}

void UMyExperienceManagerComponent::CallOrRegister_OnExperienceLoaded(
    FMyOnExperienceLoaded::FDelegate&& Delegate)
{
    if (bExperienceLoaded)
    {
        Delegate.Execute(CurrentExperience);
    }
    else
    {
        OnExperienceLoaded.Add(MoveTemp(Delegate));
    }
}

void UMyExperienceManagerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (bExperienceLoaded && CurrentExperience)
    {
        // Undo the actions in the same world; no action here pauses deactivation.
        FGameFeatureDeactivatingContext Context(TEXT(""), [](FStringView) {});
        if (const FWorldContext* WorldContext = GEngine->GetWorldContextFromWorld(GetWorld()))
        {
            Context.SetRequiredWorldContextHandle(WorldContext->ContextHandle);
        }
        for (UGameFeatureAction* Action : CurrentExperience->Actions)
        {
            if (Action)
            {
                Action->OnGameFeatureDeactivating(Context);
                Action->OnGameFeatureUnregistering();
            }
        }
    }

    Super::EndPlay(EndPlayReason);
}
```

GameMode 选择体验并将其移交。 `AGameModeBase::InitGame` 在比赛前运行
state 存在，因此解析那里的 id 并在 `InitGameState` 运行后将其推送到组件：

```cpp
void AMyGameMode::InitGameState()
{
    Super::InitGameState();

    const FPrimaryAssetId ExperienceId(FPrimaryAssetType(TEXT("MyExperience")),
        FName(TEXT("B_MyDeathmatch")));

    if (UMyExperienceManagerComponent* ExperienceManager =
        GameState->FindComponentByClass<UMyExperienceManagerComponent>())
    {
        ExperienceManager->SetCurrentExperience(ExperienceId);
    }
}
```

---

<a id="consuming-the-experience"></a>
## 使用体验

任何依赖于提供功能的组件的东西都必须等待，而不是假设它们存在于
`BeginPlay`：

```cpp
void UMyPawnComponent::BeginPlay()
{
    Super::BeginPlay();

    if (AGameStateBase* GameStateBase = GetWorld()->GetGameState())
    {
        if (UMyExperienceManagerComponent* ExperienceManager =
            GameStateBase->FindComponentByClass<UMyExperienceManagerComponent>())
        {
            ExperienceManager->CallOrRegister_OnExperienceLoaded(
                FMyOnExperienceLoaded::FDelegate::CreateUObject(
                    this, &UMyPawnComponent::OnExperienceReady));
        }
    }
}

void UMyPawnComponent::OnExperienceReady(const UMyExperienceDefinition* Experience)
{
    // All feature plugins are active: injected components exist and can be configured.
}
```

对于一种体验中的每个Actor排序，更喜欢引擎的初始状态系统
（`UGameFrameworkComponentManager::ChangeFeatureInitState` 和
`IGameFrameworkInitStateInterface`) 超过体验级别等待；请参阅初始化状态系统部分
的这个技能。
