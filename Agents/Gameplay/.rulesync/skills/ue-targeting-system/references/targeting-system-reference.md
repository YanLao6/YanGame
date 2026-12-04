# TargetingSystem 完整参考手册（UE 5.8）

基于 UE 5.8 源码 `Plugins/Experimental/GameplayTargetingSystem/Source/GameplayTargetingSystem/` 整理。

---

## 1. 插件与模块元信息

| 项目 | 值 |
|---|---|
| 插件路径 | `Engine/Plugins/Experimental/GameplayTargetingSystem/TargetingSystem.uplugin` |
| 插件状态 | `IsBetaVersion: true`，`EnabledByDefault: false` |
| 模块名 | `TargetingSystem`（Runtime，LoadingPhase: `Default`） |
| 公共依赖 | `Core`, `CoreUObject`, `Engine`, `GameplayTasks`, `GameplayAbilities`, `GameplayTags` |
| 私有依赖 | `DeveloperSettings` |
| 日志类别 | `LogTargetingSystem`（宏 `TARGETING_LOG(Verbosity, Format, ...)`） |
| Stats / CSV | `STATGROUP_TargetingSystem` / `CSV_SCOPED_TIMING_STAT_EXCLUSIVE(TargetingSystem)` |

---

## 2. 核心数据结构与 DataStore 速查

### 2.1 `FTargetingRequestHandle`

- 字段：`uint32 Handle = 0`（从 1 递增生成）。
- 方法：`IsValid()`、`Reset()`、`GetReleaseHandleDelegate()`。
- **网络限制**：`WithNetSerializer = true`，但 `NetSerialize` 直接 `TARGETING_LOG(Fatal, ...)`，**严禁网络复制或 RPC 传输**。

### 2.2 内置全局 DataStore 一览

所有 DataStore 位于命名空间 `UE::TargetingSystem`，底层均为 `TSortedMap<FTargetingRequestHandle, Type>`，在 `FTargetingRequestHandle::GetReleaseHandleDelegate()` 触发时自动 `Remove(Handle)`。

| 结构体类型 | 全局变量名 | 便捷访问 | 是否被 `AddReferencedObjects` 追踪 GC |
|---|---|---|---|
| `FTargetingRequestData` | `GTargetingRequestDataStore` | `FTargetingRequestData::Find/FindOrAdd` | 否（仅存 `TargetingSubsystem*`、`bComplete`、回调） |
| `const FTargetingTaskSet*` | `GTargetingTaskSetDataStore` | `FTargetingTaskSet::Find/FindOrAdd` | **是**（追踪 `TaskSet->Tasks`） |
| `FTargetingSourceContext` | `GTargetingSourceDataStore` | `FTargetingSourceContext::Find/FindOrAdd` | **是**（追踪 `SourceActor`, `InstigatorActor`, `SourceObject`） |
| `FTargetingDefaultResultsSet` | `GTargetingResultsDataStore` | `FTargetingDefaultResultsSet::Find/FindOrAdd` | 否（`FHitResult` 内为 `FActorInstanceHandle` / 弱引用） |
| `FTargetingAsyncTaskData` | `GTargetingAsyncTaskDataStore` | `FTargetingAsyncTaskData::Find/FindOrAdd` | 否（纯 POD 状态机字段） |
| `FTargetingImmediateTaskData` | `GTargetingImmediateTaskDataStore` | `FTargetingImmediateTaskData::Find/FindOrAdd` | 否（仅 `bReleaseOnCompletion`） |
| `FCollisionQueryTaskData` | `GTargetingDataStoreFCollisionQueryTaskData` | `TTargetingDataStore<FCollisionQueryTaskData>::Find/FindOrAdd` | **是**（追踪 `IgnoredActors`） |
| `FTargetingDebugData` (`ENABLE_DRAW_DEBUG`) | `GTargetingDebugDataStore` | `FTargetingDebugData::Find/FindOrAdd` | 否（仅编辑器调试数据） |

### 2.3 关键结构体字段

#### `FTargetingSourceContext`
| 字段 | 类型 | 说明 |
|---|---|---|
| `SourceActor` | `TObjectPtr<AActor>` | 发起索敌的 Actor（角色、投射物等） |
| `InstigatorActor` | `TObjectPtr<AActor>` | 归属施法者（例如投射物的发射者） |
| `SourceLocation` | `FVector` | 当 `SourceActor` 为空时的回退起点 |
| `SourceSocketName` | `FName` | 可选 Socket 名（**内置 AOE/Trace 默认不读取，[Code] 需子类覆写 `GetSourceLocation`**） |
| `SourceObject` | `TObjectPtr<UObject>` | 可选上下文对象（如技能、组件等） |

#### `FTargetingDefaultResultData` & `FTargetingDefaultResultsSet`
| 字段 | 类型 | 说明 |
|---|---|---|
| `TargetResults` | `TArray<FTargetingDefaultResultData>` | 当前候选目标数组 |
| `HitResult` | `FHitResult` | 目标命中信息（Actor、Component、Location、ImpactPoint、Distance 等） |
| `Score` | `float` | 排序累加分值（初始 `0.0f`） |

#### `FTargetingAsyncTaskData`
| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `CurrentAsyncTaskIndex` | `int32` | `INDEX_NONE` | 当前执行到的 Task 下标（初始化为 `0`） |
| `CurrentAsyncTaskState` | `ETargetingTaskAsyncState` | `Unitialized` | `Unitialized` → `Initialized` → `Executing` → `Completed` |
| `bAsyncRequest` | `uint8 : 1` | `false` | 标记是否为异步请求 |
| `bReleaseOnCompletion` | `uint8 : 1` | `false` | 完成后自动调用 `ReleaseTargetRequestHandle` |
| `bRequeueOnCompletion` | `uint8 : 1` | `false` | 完成后清空结果并重新放回异步队列尾（优先于 `bReleaseOnCompletion`） |

#### `FTargetingImmediateTaskData`
| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `bReleaseOnCompletion` | `uint8 : 1` | `false` | `ExecuteTargetingRequestWithHandle` 完成后自动释放 Handle |

---

## 3. `UTargetingSubsystem` API 速查

| 函数 | 蓝图可用 | 说明 |
|---|---|---|
| `Get(const UWorld*)` / `GetTargetingSubsystem(const UObject*)` | C++ | 获取当前 GameInstance 的 `UTargetingSubsystem` |
| `CreateTargetRequestHandle()` | C++ | 创建空 Handle（不配置任何 DataStore） |
| `MakeTargetRequestHandle(Preset, SourceContext)` | C++ | 创建 Handle 并写入 `FTargetingTaskSet` 与 `FTargetingSourceContext` |
| `ReleaseTargetRequestHandle(Handle&)` | C++ | 重置 Handle 并广播释放所有 DataStore（调试开启时跳过广播） |
| `ExecuteTargetingRequestWithHandle(Handle, Delegate, DynamicDelegate)` | C++ | 即时执行；按 `FTargetingImmediateTaskData::bReleaseOnCompletion` 决定是否释放 |
| `ExecuteTargetingRequest(Preset, SourceContext, DynamicDelegate)` | 是 | 蓝图即时执行；正常路径自动释放 Handle |
| `StartAsyncTargetingRequestWithHandle(Handle, Delegate, DynamicDelegate)` | C++ | 加入异步队列；按 `FTargetingAsyncTaskData` 标志决定释放或重排队 |
| `StartAsyncTargetingRequest(Preset, SourceContext, DynamicDelegate)` | 是 | 蓝图异步执行；返回 Handle，**不会自动释放** |
| `RemoveAsyncTargetingRequestWithHandle(Handle&)` | 是 | 取消当前 `Executing` Task（调 `CancelAsync`），移出队列并释放 Handle |
| `GetTargetingSourceContext(Handle)` | 是 | 获取 `FTargetingSourceContext` 副本 |
| `GetTargetingResultsActors(Handle, TArray<AActor*>&)` | 是 | 将结果中的有效 Actor **追加**到输出数组 |
| `GetTargetingResults(Handle, TArray<FHitResult>&)` | 是 | 将结果中的 `FHitResult` **追加**到输出数组 |
| `OverrideCollisionQueryTaskData(Handle, FCollisionQueryTaskData)` | 是 | 设置 `FCollisionQueryTaskData`（仅 `UTargetingSelectionTask_AOE` 读取） |

---

## 4. 内置 Task 参数与可覆写方法速查

### 4.1 `UTargetingSelectionTask_AOE`

- **形状枚举 `ETargetingAOEShape`**：`Box`、`Cylinder`、`Sphere`、`Capsule`、`SourceComponent`
- **主要属性**：
  - `ShapeType`（默认 `Box`）
  - `CollisionChannel`（默认 `ECC_PhysicsBody`）、`CollisionProfileName`、`CollisionObjectTypes`（优先级：`ObjectTypes` > `Profile != "NoCollision"` > `Channel`）
  - `DefaultSourceOffset`、`DefaultSourceRotationOffset`、`bUseRelativeOffset`
  - `bIgnoreSourceActor`、`bIgnoreInstigatorActor`、`bTraceComplex`
  - `HalfExtent`（Box / Cylinder：`X`=半径、`Z`=半高）、`Radius`（`FScalableFloat`）、`HalfHeight`（`FScalableFloat`）、`ComponentTag`（SourceComponent 查找标签）
- [Code] [DataAsset] **可覆写 `BlueprintNativeEvent`**：
  - `GetSourceLocation`、`GetSourceOffset`、`GetSourceRotation`、`GetSourceRotationOffset`

### 4.2 `UTargetingSelectionTask_Trace`

- **形状枚举 `ETargetingTraceType`**：`Line`、`Sphere`、`Capsule`、`Box`
- **主要属性**：
  - `TraceType`（默认 `Line`）、`TraceChannel`（`ETraceTypeQuery`）、`CollisionProfileName`
  - `DefaultSweptTraceRadius`、`DefaultSweptTraceCapsuleHalfHeight`、`DefaultSweptTraceBoxHalfExtentX/Y/Z`、`DefaultSweptTraceRotation`
  - `DefaultTraceLength`（默认 `10.0f`，`FScalableFloat`）、`DefaultSourceOffset`、`ExplicitTraceDirection`
  - `bComplexTrace`（默认 `false`）、`bMultiTrace`（默认 `true`，异步模式固定 Multi）、`bIgnoreSourceActor`、`bIgnoreInstigatorActor`
- [Code] [DataAsset] **可覆写 `BlueprintNativeEvent`**：
  - `GetSourceLocation`、`GetSourceOffset`、`GetTraceDirection`、`GetTraceLength`
  - `GetSweptTraceRadius`、`GetSweptTraceCapsuleHalfHeight`、`GetSweptTraceBoxHalfExtents`、`GetSweptTraceRotation`
  - `GetAdditionalActorsToIgnore`

### 4.3 `UTargetingFilterTask_ActorClass`

- `RequiredActorClassFilters`（`TArray<TObjectPtr<UClass>>`，`AllowAbstract=true`）：非空时目标必须匹配其一。
- `IgnoredActorClassFilters`（`TArray<TObjectPtr<UClass>>`，`AllowAbstract=true`）：命中任一即剔除，优先级高于 Required。

### 4.4 `UTargetingSortTask_Base` & `UTargetingFilterTask_SortByDistance`

- `bAscending`（默认 `true`）：升序（`+1`）或降序（`-1`）。
- `bStableSort`（默认 `false`）：是否使用稳定排序保留同分目标的相对顺序。
- `UTargetingFilterTask_SortByDistance` 专有：
  - `bUseDistanceToNearestBlockingCollider`（默认 `false`）：使用 `ActorGetDistanceToCollision` 计算到最近阻挡碰撞面的距离平方。
  - `DistanceToCollisionChannel`（默认 `ECC_WorldDynamic`）。

---

## 5. 控制台变量（CVars）与命令速查

| CVar / 命令 | 类型 / 默认值 | 说明 |
|---|---|---|
| `ts.UseAsyncTargetingTimeSlicing` | `bool` / `true` | 是否开启异步目标队列的帧时间片限制 |
| `ts.MaxAsyncTickTime` | `float` / `0.01f` | 异步目标队列每帧最大处理时间（秒） |
| `ts.AOE.EnableComplexTracingAOE` | `bool` / `true` | 全局开关：是否允许 AOE 任务启用 `bTraceComplex` |
| `ts.debug.EnableTargetingDebugging` | `bool` / `false` | 开启调试追踪与 3D 线框绘制（**会阻止 Handle DataStore 释放**） |
| `ts.debug.ForceRequeueAsyncRequests` | `bool` / `false` | 调试模式下强制重复执行被追踪的异步请求 |
| `ts.debug.PrintTargetingDebugToLog` | `bool` / `false` | 将 `ShowDebug TargetingSystem` 内容同步输出到日志 |
| `ts.debug.TotalDebugRecentRequestsTracked` | `int32` / `5` | 即时与异步请求各自保留的最近追踪条数 |
| `ts.debug.OverrideTargetingLifeTime` | `float` / `0.0f` | 覆写调试绘制图形的持续时间（秒） |
| `ts.debug.ClearTrackedTargetRequests` | Exec 命令 | 清空并释放所有已追踪的调试请求 |
| `ShowDebug TargetingSystem` | HUD 命令 | 在屏幕上绘制当前追踪的即时与异步请求详情 |
