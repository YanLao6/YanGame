---
name: ue-networking-replication
description: >-
  [Code] 在编写多人 C++ 时使用：复制属性、选择 RPC 类型、调整相关性或休眠、注册复制的子对象或打开推送模型或 Iris。当用户提及
  'replicate a
  variable'、'OnRep'、'DOREPLIFETIME'、'GetLifetimeReplicatedProps'、'Server
  RPC'、'NetMulticast'、'WithValidation'、'COND_OwnerOnly' 时也可使用，
  'HasAuthority'、'ENetRole'、'FFastArraySerializer'、'MARK_PROPERTY_DIRTY_FROM_NAME'、'net
  dormancy'、'replication graph'、'dedicated server' 或 'listen server'。
  GAS预测和属性复制，参见ue-gameplay-abilities；对于运动复制和CMC预测，请参阅ue-character-movement。
targets:
  - '*'
claudecode:
  metadata:
    version: 2.0.0
    engine: '5.8'
---
<a id="ue-networking-replication"></a>
# UE 网络和复制

目标引擎：**UE 5.8**。下面的APIs针对5.8头文件进行了验证；旧形式列在“已弃用 - 请勿使用”下。

Actor、组件和子对象的服务器权威复制。核心APIs位于`Engine`模块（`GameFramework/Actor.h`、`Engine/NetDriver.h`、`Net/UnrealNetwork.h`）和`NetCore`模块（`Net/Core/PushModel/PushModel.h`、`Net/Serialization/FastArraySerializer.h`）。 `ELifetimeCondition` 和 `REPNOTIFY_*` 来自 `CoreUObject` (`UObject/CoreNetTypes.h`)。可选系统：Iris复制系统（`IrisCore`模块，Build.cs中的`SetupIrisSupport(Target)`）和ReplicationGraph插件（5.8中的测试版，Build.cs模块`ReplicationGraph`）。

<a id="context"></a>
## 背景

读取`.agents/ue-project-context.md`（如果存在）（模块名称、约定、启用的插件、GAS/网络设置）。如果丢失，请不要停止。

从请求和代码库中识别区域。仅询问何时两个看似合理的读数会产生不同的代码。

| 请求是关于…… |前往 |
|---|---|
| 权限检查、角色、专用服务器与监听服务器 | [网络角色、网络模式和权限](#net-roles-net-modes-and-authority) |
| [Code] 复制变量，`OnRep_`，`GetLifetimeReplicatedProps` | [属性复制](#property-replication) |
| 谁收到属性 (`COND_*`) | [生命周期条件](#lifetime-conditions) |
| 削减每帧比较成本 | [推式模式](#push-model) |
| 复制数组/清单| [快速数组序列化](#fast-array-serialization) |
| 服务器/客户端/多播调用、验证 | [远程过程调用](#remote-procedure-calls) |
| `SetOwner`，相关性，剔除，休眠 | [所有权、相关性和休眠](#ownership-relevancy-and-dormancy) |
| 复制Actor或组件拥有的`UObject` | [子对象复制](#subobject-replication) |
| 模拟物体，物理预测| [物理复制](#physics-replication) |
| Iris、`net.Iris.UseIrisReplication` | [Iris 复制系统](#iris-replication-system) |
| 50 多个连接、空间相关性 | [复制图](#replication-graph) |
| `UNetDriver`、`UNetConnection`、断线检测 | [网络驱动程序和连接](#net-driver-and-connections) |

端到端的工作示例：[复制模式](references/replication-patterns.md)。 RPC 选择表和逐字引擎 RPC 声明：[RPC 决策指南](references/rpc-decision-guide.md)。

<a id="net-roles-net-modes-and-authority"></a>
## 网络角色、网络模式和权限

`ENetRole` 在`Engine/Classes/Engine/EngineTypes.h` 中声明；访问器位于`AActor`。

```cpp
ROLE_None            // not replicated
ROLE_SimulatedProxy  // remote copy driven by replicated state
ROLE_AutonomousProxy // remote copy of the locally controlled pawn/controller
ROLE_Authority       // owns and may mutate this actor
```

从`GameFramework/Actor.h`：

```cpp
ENetRole GetLocalRole() const;
ENetRole GetRemoteRole() const;
bool HasAuthority() const;
ENetMode GetNetMode() const;
bool IsNetMode(ENetMode Mode) const;
```

`ENetMode`（`Engine/Classes/Engine/EngineBaseTypes.h`）：`NM_Standalone`、`NM_DedicatedServer`、`NM_ListenServer`、`NM_Client`。 `NM_Client` 以下的每个模式都是服务器。

| 机器| `GetLocalRole()` | `GetRemoteRole()` |
|---|---|---|
| 服务器| `ROLE_Authority` | `ROLE_AutonomousProxy` 或 `ROLE_SimulatedProxy` |
| 拥有客户| `ROLE_AutonomousProxy` | `ROLE_Authority` |
| 其他客户| `ROLE_SimulatedProxy` | `ROLE_Authority` |

在侦听服务器上，主机是`ROLE_Authority`*和*本地控制：使用`APawn::IsLocallyControlled()`跳过仅限主机或仅限客户端的路径。

<a id="property-replication"></a>
## [Code] 属性复制

```cpp
// MyReplicatedActor.h
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MyReplicatedActor.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class AMyReplicatedActor : public AActor
{
    GENERATED_BODY()

public:
    UE_API AMyReplicatedActor();

    UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
    UPROPERTY(ReplicatedUsing = OnRep_Health)
    float Health = 100.f;

    UPROPERTY(Replicated)
    int32 TeamId = 0;

    UFUNCTION()
    UE_API void OnRep_Health(float PreviousHealth);
};

#undef UE_API
```

```cpp
// MyReplicatedActor.cpp
#include "MyReplicatedActor.h"
#include "Net/UnrealNetwork.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyReplicatedActor)

AMyReplicatedActor::AMyReplicatedActor()
{
    bReplicates = true;                     // or SetReplicates(true) at runtime
    SetReplicateMovement(true);
    SetNetUpdateFrequency(10.f);            // replication considerations per second
    SetMinNetUpdateFrequency(2.f);          // throttled floor when nothing changes
    SetNetCullDistanceSquared(225000000.f); // 150 m squared
    NetPriority = 1.f;                      // still a public field in 5.8
}

void AMyReplicatedActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps); // never omit
    DOREPLIFETIME(AMyReplicatedActor, Health);
    DOREPLIFETIME_CONDITION(AMyReplicatedActor, TeamId, COND_InitialOnly);
}

void AMyReplicatedActor::OnRep_Health(float PreviousHealth)
{
    // Clients only. Must be idempotent: relevancy changes re-fire it.
}
```

规则：

- [Code] `OnRep_` 必须是 `UFUNCTION()`。它的可选单个参数是**前一个**值，并且必须与属性类型匹配。
- 只有权威机构才能写入复制的属性。 `OnRep_` 不会在进行更改的机器上触发。
- 复制结构内的`UPROPERTY(NotReplicated)`不包括成员。
- `FVector_NetQuantize` / `_NetQuantize10` / `_NetQuantize100` / `_NetQuantizeNormal` (`Engine/NetSerialization.h`) 剪切世界位置带宽：0、1 和 2 位小数，法线每个分量 16 位。
- `FRepMovement` (`Engine/Classes/Engine/ReplicatedState.h`) 当`SetReplicateMovement(true)`时携带位置/旋转/速度；[Code] 覆盖`virtual void OnRep_ReplicatedMovement()`对其进行后处理。 `UCharacterMovementComponent` 复制动作本身 — 请参阅`ue-character-movement`。
- 在连接的第一组中，每个符合条件的属性都会立即发送。保持初始状态较小并将仅生成数据推到`COND_InitialOnly`后面。

宏（`Net/UnrealNetwork.h`）：`DOREPLIFETIME`、`DOREPLIFETIME_CONDITION`、`DOREPLIFETIME_CONDITION_NOTIFY`、`DOREPLIFETIME_WITH_PARAMS`、`DOREPLIFETIME_WITH_PARAMS_FAST`、`DOREPLIFETIME_WITH_PARAMS_FAST_STATIC_ARRAY`、`DOREPLIFETIME_ACTIVE_OVERRIDE`、 `DOREPLIFETIME_ACTIVE_OVERRIDE_FAST`，`DISABLE_REPLICATED_PROPERTY`。

`FDoRepLifetimeParams` (`Net/UnrealNetwork.h`) 是`_WITH_PARAMS` 形式背后的结构：

```cpp
ELifetimeCondition Condition = COND_None;
ELifetimeRepNotifyCondition RepNotifyCondition = REPNOTIFY_OnChanged; // or REPNOTIFY_Always
bool bIsPushBased = false;
```

<a id="lifetime-conditions"></a>
## 生命周期条件

完整的`ELifetimeCondition`枚举，`CoreUObject/Public/UObject/CoreNetTypes.h`：

| 价值|发送至 |
|---|---|
| `COND_None` |每个连接 |
| `COND_InitialOnly` |仅初始束|
| `COND_OwnerOnly` |Actor拥有的联系|
| `COND_SkipOwner` |除业主外的所有人|
| `COND_SimulatedOnly` |Actor是模拟代理的连接 |
| `COND_AutonomousOnly` |Actor是自治代理的连接 |
| `COND_SimulatedOrPhysics` |模拟代理或 `bRepPhysics` Actor |
| `COND_InitialOrOwner` |最初的一群，或所有者|
| `COND_Custom` |始终符合资格；在运行时通过 active-override 宏进行切换 |
| `COND_ReplayOrOwner` |重播连接或所有者|
| `COND_ReplayOnly` |仅重播连接 |
| `COND_SimulatedOnlyNoReplay` |模拟代理，永不重播|
| `COND_SimulatedOrPhysicsNoReplay` |模拟或`bRepPhysics`，永不重播|
| `COND_SkipReplay` |除了重播连接之外的一切|
| `COND_Dynamic` |条件在运行时被覆盖；重复直到您设置一个 |
| `COND_Never` |从未被复制|
| `COND_NetGroup` | **仅限子对象** — 同一网络条件组中的连接 |

`COND_NetGroup` 与 `UE::Net::FNetConditionGroupManager`（`Net/Core/Misc/NetConditionGroupManager.h`，模块 `NetCore`）配对，通过 `UNetworkSubsystem::GetNetConditionGroupManager()` (`Net/Subsystems/NetworkSubsystem.h`) 到达：

```cpp
#include "Net/Core/Misc/NetConditionGroupManager.h"
#include "Net/Subsystems/NetworkSubsystem.h"

AddReplicatedSubObject(MySubObject, COND_NetGroup); // on the owning actor/component
UNetworkSubsystem* NetSubsystem = GetWorld()->GetSubsystem<UNetworkSubsystem>();
NetSubsystem->GetNetConditionGroupManager().RegisterSubObjectInGroup(MySubObject, FName("RedTeam"));
MyPlayerController->IncludeInNetConditionGroup(FName("RedTeam"));
```

`UE::Net::NetGroupOwner` 和 `UE::Net::NetGroupReplay` 是引擎管理的组；不要向其中添加播放器控制器。 `APlayerController` 还公开了 `RemoveFromNetConditionGroup`、`IsMemberOfNetConditionGroup` 和 `GetNetConditionGroups`。

<a id="push-model"></a>
## [Code] 推式模式

推送模型删除了复制属性的每帧 memcmp：仅当您将其标记为脏时才比较该属性。它与 **经典** 网络驱动程序和 Iris 配合使用 — 它不是 Iris 功能。

```cpp
// MyPushActor.cpp
#include "MyPushActor.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MyPushActor)

void AMyPushActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    Params.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(AMyPushActor, Ammo, Params);
}

void AMyPushActor::ConsumeAmmo(int32 Count)
{
    if (!HasAuthority())
    {
        return;
    }
    Ammo -= Count;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMyPushActor, Ammo, this);
}
```

- `MARK_PROPERTY_DIRTY_FROM_NAME(ClassName, PropertyName, Object)` 是首选标记。静态数组使用`MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY_INDEX(ClassName, PropertyName, ArrayIndex, Object)`或`MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY(ClassName, PropertyName, Object)`。
- 选择加入两次：游戏/服务器中的`bWithPushModel = true;``*.Target.cs`（仅对于编辑器目标，`TargetRules.cs:1524`默认为 true）和`Net.IsPushModelEnabled=1`（默认为 false，`PushModel.cpp:434`）。在两者都打开之前，将像往常一样比较属性。
- 当 `WITH_PUSH_MODEL` 关闭时，宏不会编译为任何内容，因此代码始终可以安全传送（例外：无推送 `MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY` 存根需要 4 个参数，`PushModel.h:489`，因此 3 参数形式无法在那里编译）。
- [Code] 通过引用改变的结构体属性需要一个访问器，在分发引用之前将其标记为脏。
- 启用推送模型后，忘记一个标记意味着该属性会默默地停止复制——这是选择加入的主要成本。

<a id="fast-array-serialization"></a>
## 快速数组序列化

`FFastArraySerializer` 仅发送更改的项目而不是整个数组。

```cpp
#include "Net/Serialization/FastArraySerializer.h"   // module NetCore
```

Item 结构源自`FFastArraySerializerItem`，并且可以实现以下任意一个：

```cpp
void PreReplicatedRemove(const struct FMyItemArray& InArraySerializer);
void PostReplicatedAdd(const struct FMyItemArray& InArraySerializer);
void PostReplicatedChange(const struct FMyItemArray& InArraySerializer);
```

数组结构源自`FFastArraySerializer`，通过`FastArrayDeltaSerialize<ItemType, ArrayType>(Items, DeltaParms, *this)`实现`NetDeltaSerialize`，并且需要`TStructOpsTypeTraits<...> { WithNetDeltaSerializer = true }`。它还可以实现数组级接收钩子：

```cpp
void PostReplicatedReceive(const FFastArraySerializer::FPostReplicatedReceiveParameters& Parameters);
```

`FPostReplicatedReceiveParameters::OldArraySize`是更新前的大小，这使得这里成为“整个列表更改，重建UI”工作的正确位置。

肮脏的规则——两者都是强制性的，而且都是“我的数组不复制”的常见来源：

- 添加或修改项目后`MarkItemDirty(Item)`。
- **删除**项目后`MarkArrayDirty()`（它也会使ID地图失效）。

全面库存实施：[复制模式，模式 3](references/replication-patterns.md)。

<a id="remote-procedure-calls"></a>
## [Code] 远程过程调用

`UFUNCTION` 网络说明符 (`UObject/ObjectMacros.h`)：`Server`、`Client`、`NetMulticast`、`Reliable`、`Unreliable`、`WithValidation`、 `BlueprintAuthorityOnly`，`BlueprintCosmetic`。 `Reliable`/`Unreliable` 仅与`Server`、`Client` 或`NetMulticast` 一起有效。

```cpp
// Client calls, server executes. WithValidation generates the _Validate pair.
UFUNCTION(Server, Reliable, WithValidation)
void ServerFireWeapon(FVector_NetQuantize Origin, FVector_NetQuantizeNormal Direction);

// Server calls, the owning client executes.
UFUNCTION(Client, Reliable)
void ClientShowKillConfirm(int32 VictimId);

// Server calls, server and every client with this actor relevant execute.
UFUNCTION(NetMulticast, Unreliable)
void MulticastPlayHitEffect(FVector_NetQuantize ImpactPoint);
```

[Code] 你写了 `_Implementation` 体；对于`WithValidation`，您还可以写入`_Validate`，并且返回`false`会断开呼叫者的连接。

| 规则|详情 |
|---|---|
| 所有权|仅当调用客户端通过其 `SetOwner` 链拥有该 actor 时，`Server` RPC 才会路由到其`APlayerController`。无主Actor挂断电话；唯一的痕迹是`LogNet`警告“Actor没有拥有连接......”（`NetDriver.cpp:8274`）。 |
| [Code] 客户RPC目标|需要一个存在拥有连接的Actor； `APlayerController`是可靠的选择。 |
| 可靠性| `Reliable`用于状态变化，`Unreliable`用于高频化妆品。不要每个tick发送`Reliable` RPC：一旦通道有超过`RELIABLE_BUFFER`（512，`NetConnection.h:82`）个未确认的可靠束，连接就会通过`ReliableBufferOverflow`（`DataChannel.cpp:1445`）关闭。 |
| 迟到者 |不重播多播。持久状态属于复制属性。 |
| 参数|仅限网络可寻址类型。既没有复制也没有稳定命名（资产、类、地图放置的角色）的`UObject*`以`nullptr`的形式到达；传递一个 id 并远程解析。 |
| 方向 |客户端调用的`Client`/`NetMulticast`永远不会发送；它们只是在该客户端本地运行（`Actor.cpp:5569-5573`、`5587-5592`）。使用`HasAuthority()`守卫呼叫站点。 |

决策表、可靠性矩阵和逐字 `PlayerController.h` 声明：[RPC 决策指南](references/rpc-decision-guide.md)。

<a id="ownership-relevancy-and-dormancy"></a>
## 所有权、相关性和休眠

```cpp
Weapon->SetOwner(OwningPlayerController);   // server only; drives RPC routing and COND_OwnerOnly
```

[Code] `AActor` 上的相关字段和挂钩：

```cpp
bAlwaysRelevant = true;       // ignore distance culling
bOnlyRelevantToOwner = true;  // owner connection only

virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
virtual float GetNetPriority(const FVector& ViewPos, const FVector& ViewDir, AActor* Viewer, AActor* ViewTarget, UActorChannel* InChannel, float Time, bool bLowBandwidth) override;
```

`SetNetCullDistanceSquared()` 设置半径平方； `NetPriority` 当带宽饱和时断开连接； `GetReplayPriority()` 对于重放录音也是如此。

休眠（`EngineTypes.h`中的`ENetDormancy`：`DORM_Never`、`DORM_Awake`、`DORM_DormantAll`、`DORM_DormantPartial`、`DORM_Initial`）：

```cpp
NetDormancy = DORM_Initial;        // constructor: map-placed actors start dormant
SetNetDormancy(DORM_DormantAll);   // runtime
FlushNetDormancy();                // push one update, then return to dormant
```

唤醒的休眠Actor与休眠时保持连接的复制器不同（`DataChannel.cpp:2510-2519`），因此通常只发送更改；频道因相关性而关闭的Actor在重新进入范围时会获得完整的初始束，从而再次触发其`OnRep_`。编写容忍重复的`OnRep_`处理程序。

<a id="subobject-replication"></a>
## [Code] 子对象复制

[Code] `bReplicateUsingRegisteredSubObjectList` 在 5.8 中默认为 **false**（`Engine/Private/Components/ActorComponent.cpp` 中的`GDefaultUseSubObjectReplicationList = false`，项目范围的 CVar `net.SubObjects.DefaultUseSubObjectReplicationList`）。选择参加每个课程，否则您注册的任何内容都不会重复：

```cpp
AMyQuestActor::AMyQuestActor()
{
    bReplicates = true;
    bReplicateUsingRegisteredSubObjectList = true;  // protected field; set in the constructor
}
```

`AActor`注册API（`GameFramework/Actor.h`）； `UActorComponent` (`Components/ActorComponent.h`) 镜像除 `ActorComponent` 变体之外的所有变体：

```cpp
void AddReplicatedSubObject(UObject* SubObject, ELifetimeCondition NetCondition = COND_None);
void RemoveReplicatedSubObject(UObject* SubObject);
void AddActorComponentReplicatedSubObject(UActorComponent* OwnerComponent, UObject* SubObject, ELifetimeCondition NetCondition = COND_None);
void RemoveActorComponentReplicatedSubObject(UActorComponent* OwnerComponent, UObject* SubObject);
void DestroyReplicatedSubObjectOnRemotePeers(UObject* SubObject);
void TearOffReplicatedSubObjectOnRemotePeers(UObject* SubObject);
bool IsUsingRegisteredSubObjectList() const;
```

`RemoveReplicatedSubObject` 仅停止未来的更新 - 客户端保留其副本。使用`DestroyReplicatedSubObjectOnRemotePeers`远程删除它，或使用`TearOffReplicatedSubObjectOnRemotePeers`留下孤立的本地副本。[Code] 子对象必须重写`virtual bool IsSupportedForNetworking() const`以返回`true`并声明自己的`GetLifetimeReplicatedProps`。

[Code] 当标志为 false 时，引擎会调用仍然存在的虚拟：

```cpp
virtual bool ReplicateSubobjects(class UActorChannel* Channel, class FOutBunch* Bunch, FReplicationFlags* RepFlags) override;
```

[Code] 在其中，转发到`Super::`并调用`Channel->ReplicateSubobject(SubObject, *Bunch, *RepFlags)`。注册子对象：[复制模式，模式 5](references/replication-patterns.md)。

<a id="physics-replication"></a>
## 物理复制

`EPhysicsReplicationMode` (`EngineTypes.h`) 选择模拟身体的校正方式：`Default`、`PredictiveInterpolation`、`Resimulation`、`None`。

```cpp
SetPhysicsReplicationMode(EPhysicsReplicationMode::PredictiveInterpolation);
EPhysicsReplicationMode Mode = GetPhysicsReplicationMode();
```

`PredictiveInterpolation`和`Resimulation`需要项目设置→物理→物理预测。使每个交互体保持相同的模式。对于回滚式网络物理，使用`UNetworkPhysicsComponent`（`Engine/Public/Physics/NetworkPhysicsComponent.h`）和`APlayerController`（`ClientSetupNetworkPhysicsTimestamp`，`ServerSendLatestAsyncPhysicsTimestamp`）上的`FAsyncPhysicsTimestamp`握手；碰撞和车身设置属于`ue-physics-collision`。

<a id="iris-replication-system"></a>
## Iris 复制系统

Iris 是替代复制后端（插件 `Iris`，5.8 中的 Beta 标志；Epic 的 5.8 注释称其为被许可方的生产就绪）。运行时模块`IrisCore`位于`Source/Runtime/Net/Iris`下，引擎胶水位于`Engine/Public/Net/Iris`下。

- 在模块的Build.cs中启用：`SetupIrisSupport(Target);`
- 启用`Iris`插件（`EnabledByDefault: false`）并设置运行时开关`net.Iris.UseIrisReplication=1`；它默认为 0，即经典复制系统 (`IrisConfig.cpp:14`)。
- 属性声明、RPC、条件和推送模型均未更改。 Iris 更改后端，而不是面向游戏的API。

[Code] 当 Iris 处于活动状态时，Actor 挂钩 (`GameFramework/Actor.h`)：

```cpp
virtual void FillReplicationParams(const FFillReplicationParamsContext& Context, FActorReplicationParams& OutParams) override; // public
virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams&) override;                                        // protected
virtual void OnStopReplicationForIris(const FOnStopReplicationParams&) override;                                              // protected
```

`UReplicationBridge` 和 `UObjectReplicationBridge` (`Iris/ReplicationSystem/`) 是内部的；游戏代码不应该源自它们。 `UReplicationBridge` 不再具有以前的单独基类；将其视为内部。

<a id="replication-graph"></a>
## [Code] 复制图

对于高连接数，请使用 ReplicationGraph 插件（5.8 中的测试版）替换每个连接相关性扫描。 Build.cs模块：`ReplicationGraph`。

```ini
; DefaultEngine.ini
[/Script/OnlineSubsystemUtils.IpNetDriver]
ReplicationDriverClassName="/Script/MyGame.MyReplicationGraph"
```

```cpp
// MyReplicationGraph.h
#pragma once

#include "CoreMinimal.h"
#include "ReplicationGraph.h"
#include "MyReplicationGraph.generated.h"

#define UE_API MYGAME_API

UCLASS(MinimalAPI)
class UMyReplicationGraph : public UReplicationGraph
{
    GENERATED_BODY()

public:
    UE_API virtual void InitGlobalActorClassSettings() override;
    UE_API virtual void InitGlobalGraphNodes() override;
    UE_API virtual void InitConnectionGraphNodes(UNetReplicationGraphConnection* ConnectionManager) override;
};

#undef UE_API
```

节点类（`ReplicationGraph.h`）：`UReplicationGraphNode_GridSpatialization2D`（世界网格），`UReplicationGraphNode_AlwaysRelevant`（游戏状态，管理者），`UReplicationGraphNode_AlwaysRelevant_ForConnection`（控制器，玩家状态），`UReplicationGraphNode_ActorList`（手工构建列表），`UReplicationGraphNode_DormancyNode`，`UReplicationGraphNode_DynamicSpatialFrequency`。

<a id="net-driver-and-connections"></a>
## 网络驱动程序和连接

`UNetDriver` (`Engine/Classes/Engine/NetDriver.h`) 拥有连接并驱动世界的复制。

```cpp
if (UNetDriver* Driver = GetWorld()->GetNetDriver())
{
    // Driver->ClientConnections — server side, one per client
    // Driver->ServerConnection  — client side, the single upstream connection
}
```

`UNetConnection` (`Engine/Classes/Engine/NetConnection.h`) 是一个客户端的连接。使用`AActor::GetNetConnection()`到达它（被`APlayerController`覆盖）。分屏玩家会在父级上悬挂一个`UChildConnection` (`Engine/ChildConnection.h`)。

```cpp
UE::Net::FConnectionHandle Handle = Connection->GetConnectionHandle();
UNetConnection* Found = Driver->GetConnectionByHandle(Handle);
const bool bGone = Connection->IsClosingOrClosed();          // USOCK_Closing or USOCK_Closed
EConnectionState State = Connection->GetConnectionState();
```

[Code] 优先使用 `AGameModeBase::Logout` 进行断开连接处理，而不是轮询连接状态。

`APlayerController`仅存在于服务器及其所属客户端上。每个客户需要的数据位于`APawn`、`APlayerState` 或`AGameStateBase` — 请参阅`ue-gameplay-framework`。

<a id="deprecated-do-not-use"></a>
## 已弃用 — 请勿使用

| 不排放 |在 5.8 中使用 |来源 |
|---|---|---|
| `NetUpdateFrequency = X;` | `SetNetUpdateFrequency(X)` / `GetNetUpdateFrequency()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h` |
| `MinNetUpdateFrequency = X;` | `SetMinNetUpdateFrequency(X)` / `GetMinNetUpdateFrequency()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h` |
| `NetCullDistanceSquared = X;` | `SetNetCullDistanceSquared(X)` / `GetNetCullDistanceSquared()` | `UE_DEPRECATED(5.5)` 于 `GameFramework/Actor.h` |
| [Code] `virtual void BeginReplication()` | `OnReplicationStartedForIris` 或 `FillReplicationParams` | `UE_DEPRECATED(5.7)` 于 `GameFramework/Actor.h` |
| [Code] `virtual void EndReplication(EEndPlayReason::Type)` | `OnStopReplicationForIris` | `UE_DEPRECATED(5.7)` 于 `GameFramework/Actor.h` |
| [Code] `BeginReplication(const FActorReplicationParams&)` |覆盖`FillReplicationParams`| `UE_DEPRECATED(5.7)` 于 `GameFramework/Actor.h` |
| `UNetConnection::GetConnectionId()` | `GetConnectionHandle()` | `UE_DEPRECATED(5.6)` 于 `Engine/NetConnection.h` |
| `UNetConnection::SetConnectionId()` |无 — 外部代码不得设置它（`SetConnectionHandle()` 受保护，`NetConnection.h:2006`）| `UE_DEPRECATED(5.6)` 于 `Engine/NetConnection.h` |
| `UNetConnection::GetParentConnectionId()` | `GetConnectionHandle()` | `UE_DEPRECATED(5.6)` 于 `Engine/NetConnection.h` |
| `UNetDriver::GetConnectionById(uint32)` | `GetConnectionByHandle(FConnectionHandle)` | `UE_DEPRECATED(5.6)` 于 `Engine/NetDriver.h` |
| `UNetDriver::SetPendingDestruction()` | `RequestNetDriverDestruction()` | `UE_DEPRECATED(5.6)` 于 `Engine/NetDriver.h` |
| `FPostReplicatedReceiveParameters::bHasMoreUnmappedReferences` |仅限阅读`OldArraySize` | `UE_DEPRECATED(5.4)` 于 `Net/Serialization/FastArraySerializer.h` |
| `UObjectReplicationBridge::DetachInstanceFromRemote` | `DetachRootObjectFromRemote` / `DetachSubObjectFromRemote` | `UE_DEPRECATED(5.8)` 于 `Iris/ReplicationSystem/ObjectReplicationBridge.h` |
| `UNetObjectFactory::FDestroyedContext` | `FDetachContext` | `UE_DEPRECATED(5.8)` 于 `Iris/ReplicationSystem/NetObjectFactory.h` |

<a id="common-mistakes"></a>
## 常见错误

[Code] **假设注册的子对象列表打开：**它默认为 false，因此 `AddReplicatedSubObject` 单独不会复制任何内容。在构造函数中设置`bReplicateUsingRegisteredSubObjectList = true`（或翻转`net.SubObjects.DefaultUseSubObjectReplicationList`）并使用`IsUsingRegisteredSubObjectList()`确认。

[Code] **省略 `Super::GetLifetimeReplicatedProps`：** 每个继承的复制属性都会被删除，包括 `AActor` 和 `APawn` 上的引擎状态。始终先致电`Super`。

[Code] **在客户端上改变复制状态：**下一个服务器更新会覆盖它并且不会发生回滚。使用`if (!HasAuthority()) return;`进行防护并应用`OnRep_`中的权威值。

[Code] **不带标记的推送模型：**使用 `Params.bIsPushBased = true` 声明且从未标记为脏的属性只会停止复制。每个写入路径都需要`MARK_PROPERTY_DIRTY_FROM_NAME`。

**从没有 `MarkArrayDirty()` 的快速阵列中删除：** 删除不会到达客户端。 `MarkItemDirty` 仅涵盖突变。

[Code] **使用`NetMulticast`作为持久状态：**迟加入者永远不会收到它。多播适用于一次性修饰；状态属于复制属性。

**服务器 RPC 位于无主Actor上：** 呼叫被丢弃，仅显示 `LogNet` 警告。生成后在服务器上调用`SetOwner()`，并保持链完整直到`APlayerController`。

[Code] **非`UFUNCTION` `OnRep_`:** UHT 拒绝指向普通成员函数的`ReplicatedUsing`。在其上方声明 `UFUNCTION()`。

[Code] **服务器 RPC 没有 `WithValidation` 会改变状态：** 客户端可以发送任何参数值。在`_Validate`中验证，或者更好的是，发送一个id并查找服务器端的权威数据。

[Code] **`OnRep_` 非幂等：** 相关性更改重新发送完整状态并重新触发回调。不要将`OnRep_`视为“恰好一次”事件。

<a id="related-skills"></a>
## 相关技能

- `ue-cpp-foundations` — `UPROPERTY`/`UFUNCTION` 说明符参考、模块包含、反射基础知识
- `ue-gameplay-framework` — `AGameModeBase`（仅限服务器）、`AGameStateBase`/`APlayerState` 复制范围、`APawn` 拥有
- `ue-gameplay-abilities` — GAS 预测按键、属性集复制、玩法效果复制模式
- `ue-character-movement` — CMC 棋步复制、保存棋步、服务器修正和网络平滑
- `ue-actor-component-architecture` — 组件生命周期，`SetIsReplicated`，子对象所有权
- `ue-async-threading` — 线程外工作提供复制状态、任务图和异步模式
- `ue-serialization-savegames` — 会话结束后持续存在的状态，`NetSerialize` 与 `Serialize`
- `ue-gameplay-tags-messaging` — 本机和 ini 游戏标签、容器、查询和异步消息系统
- `ue-mover` — Mover 插件：移动模式、分层移动和回滚网络
- `ue-physics-collision` — 碰撞通道、痕迹、重叠和混沌物理
- `ue-world-level-streaming` — 世界分区、关卡流、数据层和旅行
