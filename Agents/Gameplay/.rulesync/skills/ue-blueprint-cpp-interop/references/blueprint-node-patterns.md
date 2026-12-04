<a id="blueprint-node-patterns-libraries-latent-actions-async-actions"></a>
# Blueprint 节点模式 — 库、Latent 操作、异步操作

技能正文中总结的节点形状的完整实现。已根据 UE 5.8（`Runtime/Engine/Classes/Kismet/`、`Runtime/Engine/Public/LatentActions.h`、`Runtime/Engine/Classes/Engine/LatentActionManager.h`、`Runtime/Engine/Classes/Engine/CancellableAsyncAction.h`）进行验证。

<a id="choosing-a-node-shape"></a>
## 选择节点形式

| 该节点必须... |使用 |
|---|---|
| 立即返回 | `UFUNCTION(BlueprintCallable)` / `BlueprintPure` |
| 保持一个执行引脚直到满足条件，Tick驱动 |Latent 操作（`FPendingLatentAction`）|
| [Code] 当事件到达时触发多个执行引脚之一，可能不止一次 | `UBlueprintAsyncActionBase` |
| [Code] 执行以上操作即可从Blueprint取消 | `UCancellableAsyncAction` |
| 活动时运行每一帧 |Latent 操作；它的 `UpdateOperation` 每个刻度被调用一次 |

Latent 节点只能存在于事件图中：Blueprint编译器会拒绝其他任何地方的节点，并表示“包含潜在调用，该调用不能存在于事件图之外”。异步操作节点没有这样的限制。

---

<a id="function-library-implementation"></a>
## [Code] 函数库实现

```cpp
// MyBlueprintLibrary.cpp
#include "MyBlueprintLibrary.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyBlueprintLibrary)

int32 UMyBlueprintLibrary::CountPawns(const UObject* WorldContextObject)
{
    // meta=(WorldContext="WorldContextObject") hides this pin; the graph fills it in.
    UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull);
    if (!World) { return 0; }

    int32 Count = 0;
    for (TActorIterator<APawn> It(World); It; ++It) { ++Count; }
    return Count;
}

AActor* UMyBlueprintLibrary::FindAttachedActorOfClass(AActor* Target, TSubclassOf<AActor> ActorClass)
{
    if (!Target || !ActorClass) { return nullptr; }

    TArray<AActor*> Attached;
    Target->GetAttachedActors(Attached);
    for (AActor* Actor : Attached)
    {
        if (Actor->IsA(ActorClass)) { return Actor; }
    }
    return nullptr;
}

void UMyBlueprintLibrary::TryConsume(int32 Available, int32 Amount, EMyConsumeResult& Result)
{
    Result = (Available >= Amount) ? EMyConsumeResult::Consumed : EMyConsumeResult::NotEnough;
}
```

[Code] `EGetWorldErrorMode` (`Engine/Engine.h:62`) 具有三个值：`ReturnNull`、`LogAndReturnNull` 和 `Assert`。在库代码中使用`LogAndReturnNull`，以便误用的节点记录而不是崩溃。

引擎使用的其他世界上下文分辨率：`GEngine->GetWorldFromContextObjectChecked(Object)`（当 null 是一个错误时），并采用 `AActor*`/`UActorComponent*` 参数和 `meta=(DefaultToSelf="Target")` 并调用 `Target->GetWorld()`。

---

<a id="latent-actions"></a>
## Latent 操作

<a id="the-complete-action-class"></a>
### [Code] 完整的动作类

```cpp
// MyWaitAction.h
#pragma once
#include "CoreMinimal.h"
#include "Engine/LatentActionManager.h"
#include "LatentActions.h"

/** Counts down and triggers its output link when the time remaining reaches zero. */
class FMyWaitAction : public FPendingLatentAction
{
public:
    float TimeRemaining;
    FName ExecutionFunction;
    int32 OutputLink;
    FWeakObjectPtr CallbackTarget;

    FMyWaitAction(float Duration, const FLatentActionInfo& LatentInfo)
        : TimeRemaining(Duration)
        , ExecutionFunction(LatentInfo.ExecutionFunction)
        , OutputLink(LatentInfo.Linkage)
        , CallbackTarget(LatentInfo.CallbackTarget)
    {
    }

    /** Called once per tick of the owning object while the action is pending. */
    virtual void UpdateOperation(FLatentResponse& Response) override
    {
        TimeRemaining -= Response.ElapsedTime();
        Response.FinishAndTriggerIf(TimeRemaining <= 0.f, ExecutionFunction, OutputLink, CallbackTarget);
    }

    /** The object that started the action was collected; no more UpdateOperation calls follow. */
    virtual void NotifyObjectDestroyed() override {}

    /** The graph abandoned the action (for example the owning object was torn down). */
    virtual void NotifyActionAborted() override {}

#if WITH_EDITOR
    /** Shown in the Blueprint debugger's pending-latent-action list. */
    virtual FString GetDescription() const override
    {
        return FString::Printf(TEXT("Wait (%.2f seconds left)"), TimeRemaining);
    }
#endif
};
```

`FLatentActionInfo` 是 `USTRUCT(BlueprintInternalUseOnly)` (`Engine/LatentActionManager.h:17`)，因此该参数永远不会显示为面向用户的引脚 — 图将其填充。它携带操作必须复制的四个字段：`Linkage`（输出执行链接索引）、`UUID`（标识此节点实例）、 `ExecutionFunction`（要恢复的图形函数）和`CallbackTarget`（拥有图形的对象）。将 `CallbackTarget` 存储为 `FWeakObjectPtr`，切勿存储为原始指针。

`FLatentResponse` (`LatentActions.h:9`) 优惠：

| 致电 |效果|
|---|---|
| `ElapsedTime()` |本次更新的增量时间 |
| `DoneIf(bool)` |删除操作而不触发任何链接 |
| `TriggerLink(ExecutionFunction, LinkID, CallbackTarget)` |触发一个链接并继续运行 |
| `FinishAndTriggerIf(bool, ExecutionFunction, LinkID, CallbackTarget)` |当条件为真时触发链接并删除操作 |

[Code] 具有多个输出执行引脚的节点使用不同的 `LinkID` 值（分配的图形的 `Linkage` 值）调用`TriggerLink`，并以 `DoneIf(true)` 结束。

<a id="registering-the-action"></a>
### 注册动作

```cpp
// MyLatentLibrary.cpp
#include "MyLatentLibrary.h"
#include "MyWaitAction.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyLatentLibrary)

void UMyLatentLibrary::WaitSeconds(const UObject* WorldContextObject, float Duration, FLatentActionInfo LatentInfo)
{
    if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull))
    {
        FLatentActionManager& Manager = World->GetLatentActionManager();
        if (Manager.FindExistingAction<FMyWaitAction>(LatentInfo.CallbackTarget, LatentInfo.UUID) == nullptr)
        {
            Manager.AddNewAction(LatentInfo.CallbackTarget, LatentInfo.UUID, new FMyWaitAction(Duration, LatentInfo));
        }
    }
}
```

经理拥有该操作并将其删除；切勿自行删除它，也切勿将指针保持在`AddNewAction`之上。

<a id="retriggerable-variant"></a>
### 可重新触发的变体

`UKismetSystemLibrary::RetriggerableDelay` 重用现有的操作而不是忽略调用：

```cpp
FLatentActionManager& Manager = World->GetLatentActionManager();
if (FMyWaitAction* Existing = Manager.FindExistingAction<FMyWaitAction>(LatentInfo.CallbackTarget, LatentInfo.UUID))
{
    Existing->TimeRemaining = Duration;      // reset instead of stacking a second action
}
else
{
    Manager.AddNewAction(LatentInfo.CallbackTarget, LatentInfo.UUID, new FMyWaitAction(Duration, LatentInfo));
}
```

<a id="the-rest-of-flatentactionmanager"></a>
### 其余`FLatentActionManager`

| 会员|使用 |
|---|---|
| `FindExistingAction<ActionType>(UObject* InActionObject, int32 UUID)` | UUID 守卫；当没有任何待处理的情况时返回 null |
| `FindExistingActionWithPredicate<ActionType, PredicateType>(UObject*, int32, const PredicateType&)` |相同，当多个操作共享一个 UUID | 时进行过滤
| `AddNewAction(UObject* InActionObject, int32 UUID, FPendingLatentAction* NewAction)` |掌握行动的所有权 |
| `RemoveActionsForObject(TWeakObjectPtr<UObject> InObject)` |取消对象的每个待处理操作 |
| `GetActiveUUIDs(UObject* InObject, TSet<int32>& UUIDList) const` |对象上的哪些节点处于待处理状态 |
| `GetDescription(UObject* InObject, int32 UUID) const` |来自操作的 `GetDescription` | 面向编辑者的文本

`Latent`/`LatentInfo`UFUNCTION元数据使图表传递填充的`FLatentActionInfo`；如果没有这两个键，参数将归零并且输出引脚永远不会触发。

---

<a id="async-actions"></a>
## [Code] 异步操作

<a id="the-complete-action"></a>
### [Code] 完整动作

[Code] 标题：查看技能正文。实施：

```cpp
// MyWaitForHealthAction.cpp
#include "MyWaitForHealthAction.h"
#include "MyStatsComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyWaitForHealthAction)

UMyWaitForHealthAction* UMyWaitForHealthAction::WaitForHealthBelow(UObject* WorldContextObject, UMyStatsComponent* Stats, double Threshold)
{
    UMyWaitForHealthAction* Action = NewObject<UMyWaitForHealthAction>();
    Action->TrackedStats = Stats;
    Action->ThresholdValue = Threshold;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
}

void UMyWaitForHealthAction::Activate()
{
    if (!TrackedStats)
    {
        OnFailed.Broadcast(0.0);
        SetReadyToDestroy();
        return;
    }
    TrackedStats->OnHealthChanged.AddDynamic(this, &UMyWaitForHealthAction::HandleHealthChanged);
}

void UMyWaitForHealthAction::HandleHealthChanged(double NewHealth)
{
    if (NewHealth <= ThresholdValue)
    {
        TrackedStats->OnHealthChanged.RemoveDynamic(this, &UMyWaitForHealthAction::HandleHealthChanged);
        OnReached.Broadcast(NewHealth);
        SetReadyToDestroy();
    }
}
```

生成节点的操作顺序：

1. 该图调用静态工厂。它执行`NewObject`，存储输入，调用`RegisterWithGameInstance(WorldContextObject)`并返回代理。
2. 该节点将每个`BlueprintAssignable`委托绑定到其输出执行引脚。
3. [Code] 节点调用`Activate()`。在那里开始工作，而不是在工厂里——工厂运行时，代表们还没有受到约束。
4. [Code] 每个完成路径都会广播并调用`SetReadyToDestroy()`。

`UBlueprintAsyncActionBase`API（`Kismet/BlueprintAsyncActionBase.h`）：

| 会员|行为 |
|---|---|
| `virtual void Activate()` | `UFUNCTION(BlueprintCallable, meta=(BlueprintInternalUseOnly="true"))`；基体是空的 |
| `virtual void RegisterWithGameInstance(const UObject* WorldContextObject)` |解析世界，然后注册其游戏实例 |
| `virtual void RegisterWithGameInstance(UGameInstance* GameInstance)` |当游戏实例已知时受保护的过载 |
| `virtual void SetReadyToDestroy()` |清除`RF_StrongRefOnFrame`并从游戏实例中取消注册 |
| [Code] `virtual void BeginDestroy()` |基础覆盖；从任何覆盖调用 `Super::BeginDestroy()` |

构造函数在每个非 CDO 实例上设置 `RF_StrongRefOnFrame`，这使得未注册的操作仅保持一帧的活动状态。 `bp.MaxAsyncActionCount`（默认 10000，`Private/Kismet/BlueprintAsyncActionBase.cpp`）确保当太多操作同时处于活动状态时 - 从未调用 `SetReadyToDestroy()` 的卡住操作会首先出现在那里。

[Code] 工厂上的`meta=(BlueprintInternalUseOnly="true")`使得Blueprint仅提供代理节点。当存在自定义 K2 节点时，`UCLASS(meta=(HasDedicatedAsyncNode))` 抑制通用 `UK2Node_AsyncAction` 节点，并且 `UCLASS(meta=(ExposedAsyncProxy=AsyncAction))` 添加携带代理对象的输出引脚。

<a id="cancellable-async-actions"></a>
### [Code] 可取消的异步操作

```cpp
// MyTimedAction.h
#pragma once
#include "CoreMinimal.h"
#include "Engine/CancellableAsyncAction.h"
#include "Engine/TimerHandle.h"
#include "MyTimedAction.generated.h"

#define UE_API MYGAME_API

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMyTimedActionSignature);

UCLASS(MinimalAPI)
class UMyTimedAction : public UCancellableAsyncAction
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="MyGame|Async", meta=(BlueprintInternalUseOnly="true", WorldContext="WorldContextObject", DisplayName="Repeat Every"))
    UE_API static UMyTimedAction* RepeatEvery(UObject* WorldContextObject, float Interval);

    UE_API virtual void Activate() override;
    UE_API virtual void Cancel() override;

    UPROPERTY(BlueprintAssignable)
    FMyTimedActionSignature OnTick;

private:
    void HandleTimer();

    FTimerHandle TimerHandle;
    float IntervalSeconds = 1.f;
};

#undef UE_API
```

```cpp
// MyTimedAction.cpp
#include "MyTimedAction.h"
#include "Engine/GameInstance.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyTimedAction)

UMyTimedAction* UMyTimedAction::RepeatEvery(UObject* WorldContextObject, float Interval)
{
    UMyTimedAction* Action = NewObject<UMyTimedAction>();
    Action->IntervalSeconds = Interval;
    Action->RegisterWithGameInstance(WorldContextObject);
    return Action;
}

void UMyTimedAction::Activate()
{
    if (FTimerManager* TimerManager = GetTimerManager())
    {
        TimerManager->SetTimer(TimerHandle, this, &UMyTimedAction::HandleTimer, IntervalSeconds, true);
    }
}

void UMyTimedAction::Cancel()
{
    if (FTimerManager* TimerManager = GetTimerManager())
    {
        TimerManager->ClearTimer(TimerHandle);
    }
    Super::Cancel();          // the base implementation calls SetReadyToDestroy()
}

void UMyTimedAction::HandleTimer()
{
    if (ShouldBroadcastDelegates())
    {
        OnTick.Broadcast();
    }
}
```

`UCancellableAsyncAction` (`Engine/CancellableAsyncAction.h`) 补充：

| 会员|行为 |
|---|---|
| `virtual void Cancel()` | `UFUNCTION(BlueprintCallable, Category="Async Action")`；基体调用 `SetReadyToDestroy()` |
| `virtual bool IsActive() const` | `UFUNCTION(BlueprintCallable)`；返回 `ShouldBroadcastDelegates()` |
| `virtual bool ShouldBroadcastDelegates() const` |一旦 `SetReadyToDestroy()` 运行，返回 `IsRegistered()` — false |
| `bool IsRegistered() const` |当操作已注册到有效的游戏实例时为 true |
| `FTimerManager* GetTimerManager() const` |已注册游戏实例的计时器管理器，或 null |
| `virtual void BeginDestroy()` |首先调用 `Cancel()`，因此收集的操作总是会清理 |

[Code] 因为 `BeginDestroy` 调用 `Cancel`，`Cancel` 覆盖必须安全运行两次，并且在垃圾回收期间安全运行：清除句柄并取消绑定委托，不生成或广播。

[Code] 始终用`ShouldBroadcastDelegates()`守护广播。在`Cancel()`或`SetReadyToDestroy()`之后，操作未注册，因此广播将驱动设计者已经停止的图表。
