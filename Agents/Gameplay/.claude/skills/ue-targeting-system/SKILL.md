---
name: ue-targeting-system
description: "在编写、配置或调试基于虚幻引擎 TargetingSystem（GameplayTargetingSystem）插件的目标选取、过滤与排序管线时使用：范围检测（AOE）、射线/扫掠检测（Trace）、多阶段筛选与加权排序、同步与异步时间片执行、GAS 技能目标选取（UAbilityTask_PerformTargeting）、蓝图异步节点（UAsyncAction_PerformTargeting）、自定义 DataStore 及碰撞忽略覆写。当用户提及 'TargetingSystem'、'GameplayTargetingSystem'、'UTargetingSubsystem'、'UTargetingPreset'、'UTargetingTask'、'FTargetingRequestHandle'、'FTargetingSourceContext'、'FTargetingTaskSet'、'FTargetingDefaultResultsSet'、'UTargetingSelectionTask_AOE'、'UTargetingSelectionTask_Trace'、'UTargetingSelectionTask_SourceActor'、'UTargetingFilterTask_ActorClass'、'UTargetingFilterTask_BasicFilterTemplate'、'UTargetingSortTask_Base'、'UTargetingFilterTask_SortByDistance'、'USimpleTargetingSelectionTask'、'USimpleTargetingFilterTask'、'USimpleTargetingSortTask'、'UAbilityTask_PerformTargeting'、'UAsyncAction_PerformTargeting'、'TTargetingDataStore' 或 'FCollisionQueryTaskData' 时也可使用。GAS 能力与效果参见 ue-gameplay-abilities；底层碰撞与场景查询参见 ue-actor-component-architecture；多人复制与 RPC 机制参见 ue-networking-replication。"
metadata:
  version: "1.0.0"
  engine: "5.8"
---

<a id="ue-targeting-system"></a>
# UE Targeting System (GameplayTargetingSystem)

目标引擎：**UE 5.8**。以下所有 API、结构体、异步状态机、DataStore 机制与边界行为均针对 UE 5.8 源码（`Plugins/Experimental/GameplayTargetingSystem`）逐一验证。

Targeting System（`GameplayTargetingSystem` 插件，UE 5.8 中标记为 `IsBetaVersion: true`）是 Epic 的数据驱动通用目标选取框架，用于 GAS 技能索敌、近战/AOE 判定、射线/扫掠检测、辅助瞄准与自定义筛选排序管线。它通过 **无状态 Task 管线（`UTargetingPreset`）** + **句柄索引的全局 DataStore（`FTargetingRequestHandle` + `TTargetingDataStore<T>`）**，支持**即时同步执行**与**分帧异步时间片执行**。

- **插件目录**：`Plugins/Experimental/GameplayTargetingSystem`（插件文件 `TargetingSystem.uplugin`）
- **Build.cs 模块名**：`"TargetingSystem"`
- **必需插件依赖**：`GameplayAbilities`（`TargetingSystem.uplugin` 自动启用）
- **公共头文件路径**：`Plugins/Experimental/GameplayTargetingSystem/Source/GameplayTargetingSystem/Public/`
- **日志类别**：`LogTargetingSystem`（宏 `TARGETING_LOG`）
- **统计组**：`STATGROUP_TargetingSystem` / CSV `TargetingSystem`
- **控制台变量前缀**：`ts.`（调试前缀 `ts.debug.`）

<a id="context"></a>
## 背景与快速导航

如果项目中存在 `.agents/ue-project-context.md`，先读取它以了解模块名、网络模型和项目约定；若不存在则直接继续。

| 请求是关于…… | 前往 |
|---|---|
| 何时使用 TargetingSystem vs 手写 Trace / EQS / GAS TargetActor | [何时使用 TargetingSystem](#when-to-use) |
| 启用插件、Build.cs 依赖与头文件包含 | [设置与依赖](#setup) |
| Subsystem、Preset、Handle、DataStore、Task 架构关系 | [核心架构与数据分层](#architecture) |
| Selection → Filter → Sort 标准管线与内置 Task 特性 | [任务管线与内置任务](#task-pipeline) |
| 即时同步 vs 异步队列、时间片、重入保护与自动重排队 | [同步与异步执行机制](#sync-and-async) |
| Handle 创建、生命周期、自动释放与内存泄漏防护 | [Handle 生命周期与 DataStore](#handle-and-datastore) |
| GAS `UAbilityTask_PerformTargeting` 与蓝图 `UAsyncAction_PerformTargeting` | [GAS 与蓝图集成](#gas-and-blueprint) |
| 自定义 C++ / 蓝图 Task 与自定义 DataStore 规范 | [自定义扩展指南](#custom-extensions) |
| ShowDebug、CVars 与可视化调试 | [调试与可视化](#debugging) |
| 源码级高频踩坑与排错 | [常见错误](#common-mistakes) |

完整可复用 C++ 代码模板见 [targeting-system-recipes.md](references/targeting-system-recipes.md)；数据模型字段、内置 Task 参数、DataStore API 与 CVars 速查见 [targeting-system-reference.md](references/targeting-system-reference.md)。

---

<a id="when-to-use"></a>
## 何时使用 TargetingSystem

| 场景 | 推荐方案 |
|---|---|
| 单次极简射线检测（如检测脚下地面、简单交互检测）且无需策划配置组合 | 直接调用 `UWorld::LineTraceSingleByChannel` |
| AI 寻找“移动点/掩体/位置网格”并持续打分 | Environment Query System (**EQS**) |
| 需要客户端交互式瞄准确认（如放置技能圈、确认/取消阶段）且需内置 GAS 网络 TargetData 同步 | GAS `AGameplayAbilityTargetActor` + `UAbilityTask_WaitTargetData` |
| 策划可配置、可复用的多步索敌管线（AOE/Trace 选人 → 阵营/类型/状态过滤 → 距离/血量/朝向综合排序） | **TargetingSystem** |
| 高频或大范围碰撞查询需要分帧时间片与异步物理查询（Async Overlap / Async Sweep） | **TargetingSystem**（异步模式） |
| 已有候选 Actor 列表，只需复用统一过滤/排序规则（`PerformFilteringRequest`） | **TargetingSystem** |

---

<a id="setup"></a>
## 设置与依赖

### 1. 启用插件与 Build.cs

在 `.uproject` 或 `.uplugin` 中启用 `"TargetingSystem"`（会自动启用 `"GameplayAbilities"`）。在游戏模块的 `*.Build.cs` 中添加：

```csharp
PublicDependencyModuleNames.AddRange(new string[]
{
    "TargetingSystem",
    "GameplayAbilities",
    "GameplayTasks",
    "GameplayTags"
});
```

### 2. 常用头文件

```cpp
#include "TargetingSystem/TargetingSubsystem.h"
#include "TargetingSystem/TargetingPreset.h"
#include "Types/TargetingSystemTypes.h"
#include "Types/TargetingSystemDataStores.h"
#include "Tasks/TargetingTask.h"
#include "Tasks/TargetingFilterTask_BasicFilterTemplate.h"
#include "Tasks/TargetingSortTask_Base.h"
#include "Tasks/CollisionQueryTaskData.h"
#include "AbilityTasks/AbilityTask_PerformTargeting.h"
```

---

<a id="architecture"></a>
## 核心架构与数据分层

TargetingSystem 采用类似 ECS 的**无状态逻辑（Task）与句柄索引状态（DataStore）完全分离**的设计：

```text
资产层 (DataAsset / Const UObject)
UTargetingPreset (UDataAsset)
  └── TargetingTaskSet: FTargetingTaskSet
        └── Tasks: TArray<TObjectPtr<UTargetingTask>>   // Instanced, Const, 无运行时成员状态
              ├── Selection Tasks (AOE / Trace / SourceActor / SimpleSelection)
              ├── Filter Tasks    (ActorClass / BasicFilterTemplate / SimpleFilter)
              └── Sort Tasks      (SortByDistance / SortTask_Base / SimpleSort)

运行时层 (UGameInstanceSubsystem + Global TSortedMap DataStores)
UTargetingSubsystem (UGameInstanceSubsystem + FTickableGameObject + FSelfRegisteringExec)
  │  CreateTargetRequestHandle() / MakeTargetRequestHandle()
  ▼
FTargetingRequestHandle (uint32 递增 ID；禁止网络序列化)
  ├── GTargetingRequestDataStore       -> FTargetingRequestData       (Subsystem 指针、bComplete、完成回调)
  ├── GTargetingTaskSetDataStore       -> const FTargetingTaskSet*    (指向 Preset 的任务列表)
  ├── GTargetingSourceDataStore        -> FTargetingSourceContext     (SourceActor/Instigator/Location/Socket/Object)
  ├── GTargetingResultsDataStore       -> FTargetingDefaultResultsSet (TArray<FTargetingDefaultResultData>: HitResult + Score)
  ├── GTargetingAsyncTaskDataStore     -> FTargetingAsyncTaskData     (当前 Task 索引、状态机、bReleaseOnCompletion、bRequeueOnCompletion)
  ├── GTargetingImmediateTaskDataStore -> FTargetingImmediateTaskData (bReleaseOnCompletion)
  ├── GTargetingDataStoreFCollisionQueryTaskData -> FCollisionQueryTaskData (额外忽略 Actor，仅 AOE 读取)
  └── [自定义] DECLARE_TARGETING_DATA_STORE(FMyCustomData)
```

### 三个核心设计原则

1. **`UTargetingTask` 强制 `Const` 无状态**：`UTargetingTask` 标记为 `UCLASS(..., Const)`，`Init` / `Execute` / `CancelAsync` 均为 `const` 方法。因为同一 `UTargetingPreset` 资产中的 Task 实例会被多个并发请求同时执行，**严禁在 Task 成员变量中存储任何按请求变化的状态**，必须存入以 `FTargetingRequestHandle` 为 Key 的 DataStore。
2. **三项必选 DataStore**：执行任何请求前必须准备好 `FTargetingRequestData`（由 Subsystem 自动初始化）、`FTargetingTaskSet` 和 `FTargetingSourceContext`；使用 `UTargetingSubsystem::MakeTargetRequestHandle(Preset, SourceContext)` 可一次性自动配置后两者。
3. **仅本地有效的 Handle**：`FTargetingRequestHandle::NetSerialize` 直接触发 `TARGETING_LOG(Fatal, ...)` 崩溃。Handle 只能在单机/单端内部使用，切勿放入 RPC 参数或 Replicated 属性；需要网络同步目标结果时，应先提取 `AActor*` / `FHitResult` 或打包进 GAS `FGameplayAbilityTargetDataHandle`。

---

<a id="task-pipeline"></a>
## 任务管线与内置任务

`FTargetingTaskSet::Tasks` 按数组下标严格顺序执行。推荐顺序为：**Selection → Filter → Sort**。

> **为什么 Sort 必须在 Filter 之后？**
> `UTargetingFilterTask_BasicFilterTemplate::Execute` 采用倒序遍历 + `RemoveAtSwap` 移除不合格目标，**会破坏数组已有顺序**。若把 Filter 放在 Sort 之后，排序结果会被打乱。

### 1. 内置 Selection Tasks

| 类名 | 机制 | 关键特性与注意事项 |
|---|---|---|
| `UTargetingSelectionTask_AOE` | 范围重叠检测（Box / Cylinder / Sphere / Capsule / SourceComponent） | - 碰撞优先级：`CollisionObjectTypes` > `CollisionProfileName != "NoCollision"` > `CollisionChannel`（默认 `ECC_PhysicsBody`）。<br>- **自动按 Actor 去重**。<br>- `Cylinder` 底层用 Box Overlap + 2D 距离平方过滤（`HalfExtent.X` 为半径，`HalfExtent.Z` 为半高，仅检测 `ActorLocation` 2D 距离）。<br>- `SourceComponent` 在异步模式下仍强制同步执行。<br>- 支持 `FCollisionQueryTaskData` 额外忽略列表与 `bUseRelativeOffset`。<br>- `bTraceComplex` 受 CVar `ts.AOE.EnableComplexTracingAOE` 控制。 |
| `UTargetingSelectionTask_Trace` | 射线/扫掠检测（Line / Sphere / Capsule / Box） | - 碰撞优先级：`CollisionProfileName != "NoCollision"` > `TraceChannel`。<br>- **自动按 Actor 去重**。<br>- 默认方向优先级：`ExplicitTraceDirection`（非零）> `APawn::GetControlRotation()` > `AActor::GetActorForwardVector()`。<br>- **异步模式下写死 `EAsyncTraceType::Multi`**，忽略 `bMultiTrace = false`。<br>- **不读取 `FCollisionQueryTaskData`**，需覆写 `GetAdditionalActorsToIgnore` 添加额外忽略 Actor。<br>- 默认不使用 `FTargetingSourceContext::SourceSocketName`，需覆写 `GetSourceLocation` 自行读取 Socket。 |
| `UTargetingSelectionTask_SourceActor` | 将 `SourceContext.SourceActor` 直接加入结果集 | 常用于对自身施加 Buff 或以自身为起点做后续筛选。 |
| `USimpleTargetingSelectionTask` | 蓝图/C++ 简化的 Selection 基类 | 覆写 `SelectTargets`，调用 `AddTargetActor`（按 Actor 去重）或 `AddHitResult`（按 Actor + Component 去重）。 |

### 2. 内置 Filter Tasks

| 类名 | 机制 | 关键特性 |
|---|---|---|
| `UTargetingFilterTask_BasicFilterTemplate` | C++ 过滤基类（`Abstract`） | 覆写 `ShouldFilterTarget` 返回 `true` 表示**剔除**该目标。底层用 `RemoveAtSwap` 原地删除。 |
| `UTargetingFilterTask_ActorClass` | 按 Actor 类型黑白名单过滤 | 先判 `IgnoredActorClassFilters`（命中即剔除），再判 `RequiredActorClassFilters`（非空时必须命中其一才保留）；无效 Actor 直接剔除。 |
| `USimpleTargetingFilterTask` | 蓝图过滤基类（继承自 `BasicFilterTemplate`） | 在蓝图中覆写 `ShouldRemoveTarget`（`BP_ShouldFilterTarget`），返回 `true` 剔除。 |

### 3. 内置 Sort Tasks

| 类名 | 机制 | 关键特性与评分规则 |
|---|---|---|
| `UTargetingSortTask_Base` | C++ 排序基类（`Abstract`） | 覆写 `GetScoreForTarget` 返回原始分值；所有目标先求 `HighestScore = max(0, RawScore)`，再将 `SafeDivide(RawScore, HighestScore) * (bAscending ? 1 : -1)` **累加**到 `FTargetingDefaultResultData::Score`，最后按 `Lhs.Score < Rhs.Score` 排序（支持 `bStableSort`）。 |
| `UTargetingFilterTask_SortByDistance` | 按到源点的距离平方排序 | 继承自 `UTargetingSortTask_Base`（类名历史遗留含 `FilterTask`）；支持 `bUseDistanceToNearestBlockingCollider` 计算到最近碰撞表面的距离平方。 |
| `USimpleTargetingSortTask` | 蓝图排序基类（继承自 `TargetingSortTask_Base`） | 在蓝图中覆写 `GetScoreForTarget`（`BP_GetScoreForTarget`）。 |

> **多 Sort Task 串联与非负分值约束**：
> 因为每个 Sort Task 都会先归一化到 `[0, 1]`（或降序 `[-1, 0]`）再累加到 `TargetResult.Score`，所以多个 Sort Task 串联天然具备**等权综合打分**能力。但务必确保 `GetScoreForTarget` **返回非负数（≥ 0）**——若所有目标都返回负数，`HighestScore` 会保持初始值 `0.f`，导致 `SafeDivide(RawScore, 0.f) == 0.f`，整轮排序完全失效。

---

<a id="sync-and-async"></a>
## 同步与异步执行机制

### 1. 即时同步执行（Immediate）

- **C++ 入口**：`UTargetingSubsystem::ExecuteTargetingRequestWithHandle(Handle, Delegate, DynamicDelegate)`
- **蓝图入口**：`UTargetingSubsystem::ExecuteTargetingRequest(Preset, SourceContext, DynamicDelegate)`
- **行为**：同步遍历 `TaskSet->Tasks`，依次调用 `Task->Init(Handle)` 与 `Task->Execute(Handle)`，全部完成后置 `bComplete = true` 并广播回调（内部会拷贝一份 `FTargetingRequestData` 再广播，安全支持在回调中递归发起新请求）。

### 2. 异步分帧执行（Async）

- **C++ 入口**：`UTargetingSubsystem::StartAsyncTargetingRequestWithHandle(Handle, Delegate, DynamicDelegate)`
- **蓝图入口**：`UTargetingSubsystem::StartAsyncTargetingRequest(Preset, SourceContext, DynamicDelegate)`
- **取消入口**：`UTargetingSubsystem::RemoveAsyncTargetingRequestWithHandle(Handle)`（会对当前 `Executing` 状态的 Task 调用 `CancelAsync()` 并释放 Handle）。

#### 异步任务状态机（`ETargetingTaskAsyncState`）

```text
Unitialized ──(Task->Init)──▶ Initialized ──(Task->Execute)──▶ Executing ──(异步回调)──▶ Completed
                                                  │                                          │
                                                  └─────(同步完成的 Task 直接设为)───────────┘
                                                                                             ▼
                                                                             CurrentAsyncTaskIndex++
                                                                             重回 Unitialized 执行下一个 Task
```

- **单帧推进与时间片（Time Slicing）**：`UTargetingSubsystem::Tick` 仅在 `AsyncTargetingRequests.Num() > 0` 时激活（`IsTickable()`）。开启 `ts.UseAsyncTargetingTimeSlicing = true`（默认开启）时，每帧总预算为 `ts.MaxAsyncTickTime`（默认 `0.01f`，即 10ms）；预算耗尽后暂停剩余请求/任务，下一帧继续。
- **挂起等待**：若某 Task 在 `Execute()` 返回时仍处于 `Executing`（例如发起 `World->AsyncOverlapByChannel` / `AsyncSweepByChannel`），管线立即 `break` 挂起该请求，直到物理异步回调中调用 `SetTaskAsyncState(Handle, ETargetingTaskAsyncState::Completed)` 后，下一帧 `Tick` 自动推进到下一个 Task。
- **重入保护**：若在 `Tick` 期间（`bTickingAsycnRequests == true`，例如某请求的完成回调中）又发起了同步或异步请求，Subsystem 会将其暂存到 `PendingTargetingRequests` / `PendingAsyncTargetingRequests`，待本帧遍历结束后在 `OnFinishedTickingAsyncRequests()` 中统一执行/入队。
- **自动重排队（持续索敌）**：设置 `FTargetingAsyncTaskData::bRequeueOnCompletion = true` 后，请求完成并广播回调后会自动清空 `TargetResults`、重置状态机并重新放回 `AsyncTargetingRequests` 队尾，实现每帧/周期性持续索敌（停止时调用 `RemoveAsyncTargetingRequestWithHandle`）。
- **切图清理**：`UTargetingSubsystem` 监听 `FCoreUObjectDelegates::PreLoadMap`，切图时自动释放所有未完成的 `AsyncTargetingRequests`，防止旧 World 无法回收。

---

<a id="handle-and-datastore"></a>
## Handle 生命周期与 DataStore

### 1. Handle 释放规则（最容易泄漏的点）

**TargetingSystem 不会隐式自动释放通过 `MakeTargetRequestHandle` / `CreateTargetRequestHandle` 创建的 Handle！**

| 调用方式 | 是否自动释放 Handle | 说明 |
|---|---|---|
| `ExecuteTargetingRequestWithHandle` (C++) | **否**（除非手动设 `FTargetingImmediateTaskData::bReleaseOnCompletion = true`） | 需在读取结果后显式调用 `ReleaseTargetRequestHandle(Handle)`，或提前设标志位。 |
| `StartAsyncTargetingRequestWithHandle` (C++) | **否**（除非手动设 `FTargetingAsyncTaskData::bReleaseOnCompletion = true`） | 回调触发后若未设标志且不手动释放，所有 DataStore 条目会永久驻留内存。 |
| `ExecuteTargetingRequest` (蓝图) | **是**（正常路径） | 内部执行完后自动释放；**例外**：若在异步回调内调用（`bTickingAsycnRequests == true`）被推迟入队，源码未设 `bReleaseOnCompletion`，需留意。 |
| `StartAsyncTargetingRequest` (蓝图) | **否** | 返回 `FTargetingRequestHandle`，蓝图需在完成回调读完结果后调用 `RemoveAsyncTargetingRequestWithHandle`。 |
| `UAbilityTask_PerformTargeting` | **是** | 内部已自动设置 `bReleaseOnCompletion = true`。 |
| `UAsyncAction_PerformTargeting` | **是** | 内部已自动设置 `bReleaseOnCompletion = true`。 |

### 2. 自定义 DataStore 与 GC 安全

通过 `TargetingSystemDataStores.h` 提供的宏即可为任意结构体声明一个随 Handle 自动销毁的全局 DataStore：

- 头文件：`DECLARE_TARGETING_DATA_STORE(FMyCustomData)`
- 源文件：`DEFINE_TARGETING_DATA_STORE(FMyCustomData)`
- 访问：`UE::TargetingSystem::TTargetingDataStore<FMyCustomData>::FindOrAdd(Handle)`
- 自动清理：`TTargetingDataStore` 构造时自动订阅 `FTargetingRequestHandle::GetReleaseHandleDelegate()`，Handle 释放时自动 `Items.Remove(Handle)`。

> **GC 注意事项**：`UTargetingSubsystem::AddReferencedObjects` 仅对内置的 `FTargetingSourceContext`、`FTargetingTaskSet` 和 `FCollisionQueryTaskData` 收集 GC 引用。**自定义 DataStore 若用于跨帧异步请求，禁止裸存 `UObject*` / `TObjectPtr`（不会被 GC 追踪，可能悬空）**，请使用 `TWeakObjectPtr<T>` 或 `TStrongObjectPtr<T>`。

---

<a id="gas-and-blueprint"></a>
## GAS 与蓝图集成

### 1. GAS 技能任务：`UAbilityTask_PerformTargeting`

提供两个静态工厂节点：
- `PerformTargetingRequest(OwningAbility, InTargetingPreset, bAllowAsync)`：使用 `GetAvatarActor()` 作为 `SourceActor` 执行完整 Preset。
- `PerformFilteringRequest(OwningAbility, TargetingPreset, InTargets, bAllowAsync)`：跳过 Selection，预先把 `InTargets` 注入 `FTargetingDefaultResultsSet`（自动去重），再运行 Preset（通常只配 Filter/Sort 任务）。

在 `OnTargetReady` 回调中，通过 `UTargetingSubsystem::GetTargetingResultsActors` 或 `GetTargetingResults` 提取结果，再构造 `FGameplayAbilityTargetDataHandle` 应用 GameplayEffect。

> **源码级注意**：`UAbilityTask_PerformTargeting::Activate()` 在同步分支末尾调用了 `EndTask()`，但**异步分支的回调里只广播了 `OnTargetReady` 而未调用 `EndTask()`**，也未覆写 `OnDestroy` 取消挂起的异步请求（虽然 Lambda 用了 `CreateWeakLambda` 不会崩溃，且 `bReleaseOnCompletion = true` 会自动回收 Handle）。若技能可能长时间存活并反复创建异步 TargetingTask，建议在回调里手动 `Task->EndTask()` 或封装项目级子类在 `OnDestroy` 中调用 `RemoveAsyncTargetingRequestWithHandle`。

### 2. 蓝图异步节点：`UAsyncAction_PerformTargeting`

非 GAS 场景（如普通 Actor、AI、组件）可在蓝图中使用：
- `Perform Targeting Async Action`（`PerformTargetingRequest`）
- `Perform Filtering Async Action`（`PerformFilteringRequest`）

两者内部均自动设置 `bReleaseOnCompletion = true`，并在 `Targeted` 广播后调用 `SetReadyToDestroy()`，且通过 `ExposedAsyncProxy = "AsyncTaskRef"` 暴露 `GetTargetingHandle()`，方便蓝图在异步完成前中途取消。

---

<a id="custom-extensions"></a>
## 自定义扩展指南

| 扩展目标 | 推荐继承基类 | 必做事项 |
|---|---|---|
| C++ 同步 Selection Task（复杂/高频） | `UTargetingTask` | 覆写 `Execute`：开头 `SetTaskAsyncState(Handle, Executing)`，向 `FTargetingDefaultResultsSet::FindOrAdd(Handle)` 写入结果，结尾 `SetTaskAsyncState(Handle, Completed)`。 |
| C++ 异步 Selection Task（如异步物理查询/分帧） | `UTargetingTask` | `Execute` 中设为 `Executing` 后发起异步操作直接返回；异步回调里写入结果并设为 `Completed`；覆写 `CancelAsync` 清理未完成状态。 |
| 蓝图快速 Selection Task | `USimpleTargetingSelectionTask` | 覆写 `SelectTargets`，调用 `AddTargetActor` / `AddHitResult`。 |
| C++ Filter Task | `UTargetingFilterTask_BasicFilterTemplate` | 覆写 `ShouldFilterTarget`（返回 `true` 剔除）；无需手动管理异步状态。 |
| 蓝图 Filter Task | `USimpleTargetingFilterTask` | 覆写 `ShouldRemoveTarget`（返回 `true` 剔除）。 |
| C++ Sort Task | `UTargetingSortTask_Base` | 覆写 `GetScoreForTarget`（返回 **≥ 0** 的分值）；无需手动排序或管理异步状态。 |
| 蓝图 Sort Task | `USimpleTargetingSortTask` | 覆写 `GetScoreForTarget`（返回 **≥ 0** 的分值）。 |

---

<a id="debugging"></a>
## 调试与可视化

在控制台依次启用调试模式与 HUD 显示：

```text
ts.debug.EnableTargetingDebugging 1
ShowDebug TargetingSystem
```

常用调试命令与 CVar：
- `ts.debug.OverrideTargetingLifeTime 3.0`：延长 AOE / Trace 3D 调试线框的留存时间（秒）。
- `ts.debug.TotalDebugRecentRequestsTracked 5`：保留最近 N 条即时请求与 N 条异步请求用于屏幕展示。
- `ts.debug.ForceRequeueAsyncRequests 1`：强制将追踪中的异步请求反复重排队，便于观察实时 3D 框体。
- `ts.debug.PrintTargetingDebugToLog 1`：将调试文本同步输出到 Log。
- `ts.debug.ClearTrackedTargetRequests`：清空并释放已缓存的调试追踪请求。

> **调试模式副作用**：当 `ts.debug.EnableTargetingDebugging 1` 开启时，`ReleaseTargetRequestHandle` 会**跳过释放 DataStore 广播**以便 HUD 继续显示历史结果；长时间开启会导致 DataStore 内存增长，调完后务必关闭或执行 `ts.debug.ClearTrackedTargetRequests`。

---

<a id="common-mistakes"></a>
## 常见错误

| 症状 / 问题 | 根因 | 正确做法 |
|---|---|---|
| **自定义 Task 在异步模式下卡死，永远不触发完成回调** | 覆写 `UTargetingTask::Execute` 后忘记调用 `SetTaskAsyncState(Handle, ETargetingTaskAsyncState::Completed)`。 | 所有直接继承 `UTargetingTask` 的子类，在 `Execute`（或异步回调）结束时必须设置状态为 `Completed`。 |
| **连续请求时出现数据串扰或并发异常** | 在 `UTargetingTask` 子类里用了 `mutable` 成员变量保存运行时数据。 | `UTargetingTask` 是所有请求共享的 `Const` 资产子对象；按请求隔离的数据必须放入 `TTargetingDataStore<T>`。 |
| **Sort Task 排序完全无效或结果顺序错乱** | ① `GetScoreForTarget` 返回了负数，导致 `HighestScore == 0` 归一化全部归零；② 把 Filter Task 放到了 Sort Task 后面，`RemoveAtSwap` 打乱了顺序。 | ① 保证 `GetScoreForTarget` 返回非负数（≥ 0）；② 严格按 **Selection → Filter → Sort** 排列 `TargetingTaskSet`。 |
| **内存随请求次数缓慢泄漏** | C++ 调用 `ExecuteTargetingRequestWithHandle` / `StartAsyncTargetingRequestWithHandle` 或蓝图调用 `StartAsyncTargetingRequest` 后未释放 Handle。 | C++ 设置 `bReleaseOnCompletion = true` 或显式调用 `ReleaseTargetRequestHandle`；蓝图优先用 `UAsyncAction_PerformTargeting`，或在回调后调用 `RemoveAsyncTargetingRequestWithHandle`。 |
| **提取目标列表时结果越来越多（包含上次的旧目标）** | `GetTargetingResultsActors` 与 `GetTargetingResults` 内部是 `Add` 追加，**不会清空输出数组**。 | 复用 `TArray` 前先调用 `OutTargets.Reset()`。 |
| **`OverrideCollisionQueryTaskData` 对 Trace Task 不生效** | 源码中只有 `UTargetingSelectionTask_AOE` 读取 `FCollisionQueryTaskData`；`UTargetingSelectionTask_Trace` 不读取它。 | Trace 任务需通过继承 `UTargetingSelectionTask_Trace` 并覆写 `GetAdditionalActorsToIgnore` 来动态忽略 Actor。 |
| **异步 Trace 设了 `bMultiTrace = false` 却返回多个目标** | `UTargetingSelectionTask_Trace::ExecuteAsyncTrace` 硬编码了 `EAsyncTraceType::Multi`。 | 异步 Trace 若只要最近单个命中，后续接一个按距离排序或截取首个目标的 Task。 |
| **尝试通过 RPC 传递 `FTargetingRequestHandle` 直接崩溃** | `FTargetingRequestHandle::NetSerialize` 内部直接 `TARGETING_LOG(Fatal, ...)`。 | 仅在本地提取 `AActor*` / `FHitResult`（或封装为 GAS `FGameplayAbilityTargetDataHandle`）后再进行网络传输。 |
| **AOE 设置了 `CollisionChannel` 却没按该通道检测** | `CollisionProfileName` 不为 `"NoCollision"` 或 `CollisionObjectTypes` 非空时会优先于 `CollisionChannel`。 | 明确清空不需要的查询项，只保留一种查询模式。 |
