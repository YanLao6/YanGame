<a id="decoupled-gameplay-messaging"></a>
# 解耦的游戏消息传递

一个游戏系统如何告诉另一个系统发生了某事，而两者都没有硬引用
方向。目标引擎：UE5.8。

<a id="choosing-a-mechanism"></a>
## 选择机制

| 机制|发货于 |寻址|线程 |有效负载|
|---|---|---|---|---|
| [Code] 子系统上的多播委托 |核心引擎|直接——听众持有子系统|游戏线程，同步|委托参数|
| `AsyncMessageSystem`插件（5.8中实验）| `Engine/Plugins/Experimental/AsyncMessageSystem` | `FAsyncMessageId`，一个带有父扇出的游戏标签 | Tick组，命名线程或任务优先级；延期| `FInstancedStruct` |
| GAS 游戏活动 | `GameplayAbilities` 插件 | `FGameplayTag` 关于能力系统组件 |游戏线程| `FGameplayEventData` |

[Code] 从代表开始。当您需要标签层次结构、线程外时，移至`AsyncMessageSystem`
侦听器或发送者不想公开的有效负载类型。当双方都结束时使用GAS事件
有一个 `UAbilitySystemComponent` — 该路径属于 `ue-gameplay-abilities`
(`UAbilitySystemBlueprintLibrary::SendGameplayEventToActor`,
`UAbilitySystemComponent::RegisterGameplayTagEvent`、`UAbilityTask_WaitGameplayEvent`）。

<a id="option-1-a-delegate-on-a-subsystem"></a>
## [Code] 选项 1 — 子系统上的委托

对于大多数游戏来说足够了，不需要任何费用，并且Blueprint一方免费获得一个红色事件节点。

```cpp
// MyScoreSubsystem.h
#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "MyScoreSubsystem.generated.h"

#define UE_API MYGAME_API

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMyScoreChanged, AActor*, Scorer, int32, NewScore);

UCLASS(MinimalAPI)
class UMyScoreSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    UPROPERTY(BlueprintAssignable, Category = "Score")
    FMyScoreChanged OnScoreChanged;

    UFUNCTION(BlueprintCallable, Category = "Score")
    UE_API void ReportScore(AActor* Scorer, int32 NewScore);
};

#undef UE_API
```

```cpp
// MyScoreSubsystem.cpp
#include "MyScoreSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyScoreSubsystem)

void UMyScoreSubsystem::ReportScore(AActor* Scorer, int32 NewScore)
{
    OnScoreChanged.Broadcast(Scorer, NewScore);
}
```

听众做`GetWorld()->GetSubsystem<UMyScoreSubsystem>()->OnScoreChanged.AddDynamic(this, &AMyHud::HandleScoreChanged)`
和拆卸时的`RemoveDynamic`。如果没有 Blueprint 需要绑定，请使用非动态 `TMulticastDelegate`。

限制，以及为什么存在下一个选项：每个侦听器必须知道子系统类型，广播是
在调用线程上同步，并且没有层次结构 - 侦听器不能说“任何分数事件”。

<a id="option-2-the-asyncmessagesystem-plugin"></a>
## 选项 2 — AsyncMessageSystem 插件

5.8 中的实验（`AsyncMessageSystem.uplugin` 中的`"IsExperimentalVersion": true`），禁用
默认。在`.uproject`中启用它并添加模块：

```csharp
PublicDependencyModuleNames.AddRange(new string[] { "GameplayTags", "AsyncMessageSystem" });
```

插件自身的依赖有`Core`、`CoreUObject`、`DeveloperSettings`、`Engine`、`GameplayTags`、
其模块加载于`PreDefault`。

<a id="the-pieces"></a>
### 碎片

| 类型 |标题|角色 |
|---|---|---|
| `FAsyncMessageSystemBase` | `AsyncMessageSystemBase.h` |抽象系统：绑定、解除绑定、队列、进程|
| `FAsyncGameplayMessageSystem` | `AsyncGameplayMessageSystem.h` |由刻度组和任务图线程驱动的具体系统 |
| `UAsyncMessageWorldSubsystem` | `AsyncMessageWorldSubsystem.h` |每个 `UWorld` 一个消息系统 |
| `FAsyncMessageId` | `AsyncMessageId.h` |消息身份 — 内部为 `FGameplayTag` |
| `FAsyncMessageHandle` | `AsyncMessageHandle.h` |标识一个绑定侦听器 |
| `FAsyncMessage` | `AsyncMessage.h` |一条排队消息及其 `FInstancedStruct` 负载副本 |
| `FAsyncMessageBindingOptions` | `AsyncMessageBindingOptions.h` |何时何地调用监听器 |
| `FAsyncMessageBindingEndpoint` | `AsyncMessageBindingEndpoint.h` |私人频道；听众只能听到自己的端点|
| `UAsyncMessageBindingComponent` | `AsyncMessageBindingComponent.h` | Actor 拥有端点的组件 |
| `FAsyncMessageStore` | `AsyncMessageStore.h` |每个绑定消息队列 |

<a id="verbatim-signatures"></a>
### 逐字签名

```cpp
// UAsyncMessageWorldSubsystem
template<class TMessageSystemType = FAsyncMessageSystemBase>
static TSharedPtr<TMessageSystemType> GetSharedMessageSystem(const UWorld* InWorld);

template<class TMessageSystemType = FAsyncMessageSystemBase>
TSharedPtr<TMessageSystemType> GetSharedMessageSystem() const;

TMulticastDelegate<void()> OnShutdownMessageSystem;
```

```cpp
// FAsyncMessageSystemBase
using FMessageCallbackFunc = TFunction<void(const FAsyncMessage&)>;

FAsyncMessageHandle BindListener(
    const FAsyncMessageId MessageId,
    FMessageCallbackFunc&& Callback,
    const FAsyncMessageBindingOptions& Options = {},
    TWeakPtr<FAsyncMessageBindingEndpoint> BindingEndpoint = nullptr);

template <typename TOwner = UObject>
FAsyncMessageHandle BindListener(
    const FAsyncMessageId MessageId,
    TWeakObjectPtr<TOwner> WeakOwnerObject,
    void(TOwner::* Callback)(const FAsyncMessage&),
    const FAsyncMessageBindingOptions& Options = {},
    TWeakPtr<FAsyncMessageBindingEndpoint> BindingEndpoint = nullptr);

template <typename TOwner>
FAsyncMessageHandle BindListener(
    const FAsyncMessageId MessageId,
    TWeakPtr<TOwner> WeakObject,
    void(TOwner::* Callback)(const FAsyncMessage&),
    const FAsyncMessageBindingOptions& Options = {},
    TWeakPtr<FAsyncMessageBindingEndpoint> BindingEndpoint = nullptr);

void UnbindListener(const FAsyncMessageHandle& HandleToUnbind);

bool QueueMessageForBroadcast(
    const FAsyncMessageId MessageId,
    FConstStructView PayloadData = nullptr,
    TWeakPtr<FAsyncMessageBindingEndpoint> BindingEndpoint = nullptr);

void ProcessMessageQueueForBinding(const FAsyncMessageBindingOptions& Options);
void Shutdown();
```

```cpp
// FAsyncMessageId
FAsyncMessageId(const FName MessageName);
FAsyncMessageId(const FGameplayTag& MessageTag);
bool IsValid() const;
FName GetMessageName() const;
FString ToString() const;
FAsyncMessageId GetParentMessageId() const;
static const FAsyncMessageId Invalid;
static void WalkMessageHierarchy(const FAsyncMessageId StartingMessage,
    TFunctionRef<void(const FAsyncMessageId MessageId)> ForEachMessageFunc);
```

```cpp
// FAsyncMessage
FAsyncMessageId GetMessageId() const;       // the message this listener bound to
FAsyncMessageId GetMessageSourceId() const; // the childmost message that actually fired
double GetQueueTimestamp() const;
uint64 GetQueueFrame() const;
uint32 GetThreadQueuedFromThreadId() const;
uint32 GetSequenceId() const;
FStructView GetPayloadView();
FConstStructView GetPayloadView() const;
template<typename TDataType> TDataType* GetPayloadData() const;
TSharedPtr<FAsyncMessageBindingEndpoint> GetBindingEndpoint() const;
```

```cpp
// FAsyncMessageHandle
bool IsValid() const;
uint32 GetId() const;
FAsyncMessageId GetBoundMessageId() const;
FString ToString() const;
TSharedPtr<FAsyncMessageBindingEndpoint> GetBindingEndpoint() const;
static const FAsyncMessageHandle Invalid;
```

```cpp
// FAsyncMessageBindingOptions
FAsyncMessageBindingOptions();                                   // defaults to UseTickGroup
FAsyncMessageBindingOptions(const ETickingGroup DesiredTickGroup);
FAsyncMessageBindingOptions(const ENamedThreads::Type NamedThreads);
FAsyncMessageBindingOptions(const UE::Tasks::ETaskPriority InTaskPriority,
    const UE::Tasks::EExtendedTaskPriority InExtendedTaskPriority);

EBindingType GetType() const;                 // UseTickGroup | UseNamedThreads | UseTaskPriorities
void SetTickGroup(const ETickingGroup DesiredTickGroup);
ETickingGroup GetTickGroup() const;
void SetNamedThreads(const ENamedThreads::Type NamedThreads);
ENamedThreads::Type GetNamedThreads() const;
void SetTaskPriorities(const UE::Tasks::ETaskPriority InTaskPriority,
    const UE::Tasks::EExtendedTaskPriority InExtendedTaskPriority = UE::Tasks::EExtendedTaskPriority::None);
UE::Tasks::ETaskPriority GetTaskPriority() const;
UE::Tasks::EExtendedTaskPriority GetExtendedTaskPriority() const;
```

`FAsyncGameplayMessageSystem` 支持从 `TG_PrePhysics` 到 `TG_PostUpdateWork` 的刻度组。

<a id="full-recipe"></a>
### 完整食谱

消息 ID 是游戏标签，因此使用本机标签宏声明它们：

```cpp
// MyMessageTags.h
#pragma once

#include "NativeGameplayTags.h"

#define UE_API MYGAME_API

UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_MyGame_Message_ScoreChanged);

#undef UE_API
```

```cpp
// MyMessageTags.cpp
#include "MyMessageTags.h"

UE_DEFINE_GAMEPLAY_TAG_COMMENT(TAG_MyGame_Message_ScoreChanged, "MyGame.Message.ScoreChanged", "Score changed broadcast");
```

有效负载是任意`USTRUCT`：

```cpp
// MyScorePayload.h
#pragma once

#include "StructUtils/InstancedStruct.h"
#include "MyScorePayload.generated.h"

#define UE_API MYGAME_API

class AActor;

USTRUCT()
struct UE_API FMyScorePayload
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<AActor> Scorer = nullptr;

    UPROPERTY()
    int32 NewScore = 0;
};

#undef UE_API
```

[Code] 监听器——在`BeginPlay`中绑定，在`EndPlay`中解除绑定：

```cpp
// MyScoreWidgetActor.h
#pragma once

#include "GameFramework/Actor.h"
#include "AsyncMessageHandle.h"
#include "MyScoreWidgetActor.generated.h"

#define UE_API MYGAME_API

struct FAsyncMessage;

UCLASS(MinimalAPI)
class AMyScoreWidgetActor : public AActor
{
    GENERATED_BODY()

public:
    UE_API virtual void BeginPlay() override;
    UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void HandleScoreChanged(const FAsyncMessage& Message);

    FAsyncMessageHandle ScoreHandle;
};

#undef UE_API
```

```cpp
// MyScoreWidgetActor.cpp
#include "MyScoreWidgetActor.h"
#include "AsyncMessageSystemBase.h"
#include "AsyncMessageWorldSubsystem.h"
#include "MyMessageTags.h"
#include "MyScorePayload.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyScoreWidgetActor)

void AMyScoreWidgetActor::BeginPlay()
{
    Super::BeginPlay();

    TSharedPtr<FAsyncMessageSystemBase> Sys = UAsyncMessageWorldSubsystem::GetSharedMessageSystem(GetWorld());
    if (Sys.IsValid())
    {
        const FAsyncMessageBindingOptions Options(TG_PostUpdateWork);
        ScoreHandle = Sys->BindListener(
            FAsyncMessageId(TAG_MyGame_Message_ScoreChanged.GetTag()),
            TWeakObjectPtr<AMyScoreWidgetActor>(this),
            &AMyScoreWidgetActor::HandleScoreChanged,
            Options);
    }
}

void AMyScoreWidgetActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    TSharedPtr<FAsyncMessageSystemBase> Sys = UAsyncMessageWorldSubsystem::GetSharedMessageSystem(GetWorld());
    if (Sys.IsValid())
    {
        Sys->UnbindListener(ScoreHandle);
    }

    Super::EndPlay(EndPlayReason);
}

void AMyScoreWidgetActor::HandleScoreChanged(const FAsyncMessage& Message)
{
    if (const FMyScorePayload* Payload = Message.GetPayloadData<const FMyScorePayload>())
    {
        UE_LOG(LogMyGame, Log, TEXT("Score %d from %s"), Payload->NewScore, *Message.GetMessageSourceId().ToString());
    }
}
```

发件人：

```cpp
// MyScoreComponent.cpp
#include "MyScoreComponent.h"
#include "AsyncMessageSystemBase.h"
#include "AsyncMessageWorldSubsystem.h"
#include "MyMessageTags.h"
#include "MyScorePayload.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyScoreComponent)

void UMyScoreComponent::BroadcastScore(AActor* Scorer, int32 NewScore)
{
    TSharedPtr<FAsyncMessageSystemBase> Sys = UAsyncMessageWorldSubsystem::GetSharedMessageSystem(GetWorld());
    if (!Sys.IsValid())
    {
        return;
    }

    FMyScorePayload Payload;
    Payload.Scorer = Scorer;
    Payload.NewScore = NewScore;

    Sys->QueueMessageForBroadcast(
        FAsyncMessageId(TAG_MyGame_Message_ScoreChanged.GetTag()),
        FInstancedStruct::Make<FMyScorePayload>(Payload));
}
```

<a id="behaviour-worth-knowing"></a>
### 值得了解的行为

- **有效负载被复制。** `QueueMessageForBroadcast` 将结构复制到消息中，以便侦听器
  在其他线程上可以安全地读取它。保持较小的有效载荷；对于昂贵的数据，将指针放入
  有效负载并自行同步。
- **传递被推迟。** 消息位于 `FAsyncMessageStore` 中，直到系统处理队列
  对于该绑定 - 下一个匹配的刻度组或异步任务。永远不要假设侦听器已经运行过
  时间`QueueMessageForBroadcast`返回。
- **当没有人在听时，它返回 false。** `QueueMessageForBroadcast` 仅在以下情况下返回 true
  消息有侦听器并已排队。
- **父扇出。** 绑定到 `MyGame.Message` 的侦听器也会接收 `MyGame.Message.ScoreChanged`。
  `GetMessageId()`是你所绑定的； `GetMessageSourceId()` 是触发的最子级消息。
  `FAsyncMessageId::WalkMessageHierarchy` 明确地遍历该链。
- **绑定和解除绑定也会被推迟。** 新侦听器进入待处理队列，以便回调可以
  绑定另一个侦听器而不改变正在迭代的数组。
- **处理弱所有权。** `TWeakObjectPtr` 和 `TWeakPtr` 重载会在以下情况下自行解除绑定：
  主人死了，所以错过的`UnbindListener`泄漏了手柄，而不是崩溃。还是解绑吧
- **同帧排序。** `GetSequenceId()` 区分排队的同一消息的多个实例
  在一帧中； `GetQueueFrame()` 和 `GetQueueTimestamp()` 记录时间。
- **端点隔离流量。** 将 `TWeakPtr<FAsyncMessageBindingEndpoint>` 传递给两个 `BindListener`
  和 `QueueMessageForBroadcast` 并且只有该端点上的听众才能听到它。添加一个
  `UAsyncMessageBindingComponent` 到一个 actor 以获得每个 actor 的端点；它创建端点
  `InitializeComponent`并在`UninitializeComponent`中将其破坏，并通过
  `IAsyncMessageBindingEndpointInterface::GetEndpoint()`。库存组件永远不会设置
  `bWantsInitializeComponent` 和 `AActor::InitializeComponents` 会跳过没有它的组件
  (`Actor.cpp:6404`)，因此交付时其端点保持为空：[Code] 对其进行子类化并设置
  构造函数中的`bWantsInitializeComponent = true`。省略端点（或传递一个空端点）并且
  使用世界默认的。
- **生命周期。** `UAsyncMessageWorldSubsystem::OnShutdownMessageSystem` 在世界系统运行时触发
  拆除 - 如果您将共享指针缓存在任何地方，则绑定它。
- **调试。** `ENABLE_ASYNC_MESSAGES_DEBUG`（默认情况下在运输之外打开）启用记录
  `FAsyncMessage` 排队时间的调用堆栈。在运输中强制启用它
  `PublicDefinitions.Add("ENABLE_ASYNC_MESSAGES_DEBUG=1");` 在您的 `Build.cs` 中。
- **不要直接构建自己的系统。** 使用`UAsyncMessageWorldSubsystem::GetSharedMessageSystem`。
  如果您确实需要一个单独的，`FAsyncMessageSystemBase::CreateMessageSystem<T>(Args...)`
  构造并启动它，并且在它被销毁之前必须调用`Shutdown()`。

<a id="not-in-the-engine-lyras-message-router"></a>
## 不在引擎中：Lyra 的消息路由器

`UGameplayMessageSubsystem` 及其监听器句柄和匹配类型枚举是 Lyra 示例代码
(`LyraGame/GameplayMessageRuntime`)，不是引擎代码。 `Engine/Source` 下不存在此类头文件或
`Engine/Plugins`，因此`#include "GameFramework/GameplayMessageSubsystem.h"`无法干净编译
项目，Blueprint“监听游戏消息”异步节点是同一示例的一部分。
要么将这些文件从 Lyra 示例复制到您自己的模块中，要么使用 `AsyncMessageSystem` — 它是
引擎端对同一问题的回答，具有相同的标记寻址、分层模型。

<a id="messaging-and-the-network"></a>
## 消息传递和网络

这些机制都不会复制。消息对于将其排队的进程来说是本地的。为跨越
连接，复制属性或调用RPC，并从`OnRep`或RPC主体广播消息
在每台机器上 — 请参阅`ue-networking-replication`。
