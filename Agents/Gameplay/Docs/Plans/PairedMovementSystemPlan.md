# 通用 CAS + ChaosMover 双人协同移动系统（PairedMovement）设计方案

## 1. 目标与边界

在 `ShinjukuShowdown` 插件中从零构建一套通用、数据驱动的 **Contextual Animation（CAS）+ ChaosMover 双人协同移动系统**，并提供独立的验证 Experience（不修改或维护旧 `UGameplayAbility_WallDrag` 及 `YanGameCore` 核心模块）。

首个验证用例：
- 资产：`/ShinjukuShowdown/Experiences/ExperienceDefinitions/WallDrag/CAS_WallDrag_DragStart.CAS_WallDrag_DragStart`（通过蓝图配置引用，C++ 零硬编码路径）。
- 运动：A 与 B 循环播放该 CAS 并同步向前移动；**空中**沿 A 的水平朝向无重力水平推进，**地面**沿 A 的朝向贴地（坡面/台阶）推进，过程中**自动地空切换**；控制权在 A，拥有 **`0.2`** 的类 `Falling` 玩家方向控制权；B 通过主从物理耦合实时跟随 A 的 CAS 相对位姿，禁用 A/B 彼此胶囊碰撞、保留双方与世界环境碰撞。
- 结束：A 松开技能键、达到最大时长、或任意一方失效/死亡时，双端同步退出 CAS 与协同 MovementMode。

---

## 2. 目录规划

| 范围 | 路径 |
|---|---|
| C++ 公开头 | `Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/` |
| C++ 实现 | `Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/PairedMovement/` |
| 单元测试 | `Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/PairedMovementTest.cpp` |
| Experience 资产 | `/ShinjukuShowdown/Experiences/ExperienceDefinitions/PairedMovement/` |
| 资产创建与校验 | 通过 live `unreal-mcp-proxy` 官方 toolsets 创建、编辑、保存并回读验证 |

---

## 3. 分层架构与数据流

```mermaid
flowchart TB
    subgraph AbilityLayer["GAS 编排与 CAS 动画层"]
        GA["UGameplayAbility_PairedMovement<br/>本地预测 + 物理帧对齐选人 + 同步调度 + WaitInputRelease/超时收尾"]
        Filter["UPairedMovementTargetingFilter<br/>前方扇区/距离/高度差/互斥状态过滤"]
        CASComp["UPairedSceneActorComponent<br/>CAS 相对位姿自动推导 + 客户端同步状态门控起播 + 禁动画 RootMotion/循环维持"]
    end

    subgraph DataLayer["同步状态与控制契约"]
        SyncState["FPairedMovementSyncState (Persistent)<br/>SessionId / Role / GroundMode / AirMode / TravelDirection / MotionParams"]
        Effect["FPairedMovementControlEffect<br/>权威同帧下发 Start / End，写入或清空同步状态"]
        Math["PairedMovementMath<br/>0.2 类 Falling 水平受控演化 / B 锚点与朝向计算"]
    end

    subgraph MoverLayer["ChaosMover 物理仿真层 (ShinjukuShowdownRuntime 独立扩展)"]
        Backend["UPairedMovementBackendComponent & InnerBackend<br/>注册 PersistentSyncState + GT 注入搭档碰撞查询忽略"]
        Sim["UPairedMovementSimulation<br/>64 帧按 ServerFrame 锁保护 Leader 环形缓冲 + OnModifyContacts 禁用 A/B 互撞"]
        EnterCheck["UChaosPairedMovementEnterCheck (Global)<br/>按接地状态路由至 GroundMode / AirMode 或 FollowMode"]
        GroundMode["UChaosPairedMoveGroundMode (: UChaosWalkingMode)<br/>WalkingExecutor 贴地/坡面/台阶 + 0.2 控制 + GroundToAirCheck"]
        AirMode["UChaosPairedMoveAirMode (: UChaosFlyingMode)<br/>AirExecutor 无重力水平推进 + 0.2 控制 + AirToGroundCheck"]
        FollowMode["UChaosPairedFollowMode (: UChaosFlyingMode)<br/>实时读取同 Solver Leader 历史快照 + 防穿墙锚点钳制 + 速度收敛"]
    end

    GA --> Filter
    GA -->|"同 SyncFrame 下发 Start/End"| Effect
    GA -->|"构建 Bindings 并推导偏移"| CASComp
    Effect --> SyncState
    SyncState --> EnterCheck
    EnterCheck -->|"Leader 在地"| GroundMode
    EnterCheck -->|"Leader 在空"| AirMode
    EnterCheck -->|"Follower"| FollowMode
    GroundMode <-->|"自动地空切换 (带迟滞带)"| AirMode
    GroundMode --> Math
    AirMode --> Math
    FollowMode --> Sim
    FollowMode --> Math
    Backend --> Sim
    CASComp -.->|"客户端轮询 SyncState.SessionId 就绪后播 CAS"| SyncState
```

---

## 4. 核心类与结构体职责

### 4.1 数据契约与纯数学（`PairedMovementTypes.h/.cpp`）

| 符号 | 类型 / 基类 | 职责 |
|---|---|---|
| `PairedMovementTags` | Native GameplayTags | `Ability.ShinjukuShowdown.PairedMovement`、`InputTag.ShinjukuShowdown.PairedMovement`、`Mover.ShinjukuShowdown.PairedMovement`（含 `.Leader` / `.Follower`）。 |
| `EPairedMovementRole` | `UENUM` | `None`、`Leader`（A）、`Follower`（B）。 |
| `FPairedMovementMotionParams` | `USTRUCT` | 纯值物理参数（可随效果复制入同步状态，PT 零 UObject 访问）：`ForwardSpeed`、`PlayerControlRatio`（默认 `0.2f`）、`ControlAcceleration`、`MaxTurnRateDegPerSec`、`MaxDurationSeconds`、`FollowerRelativeOffset`、`FollowerRelativeYawDegrees`、`FollowerMaxTrackingSpeed`、`FollowerTurnRateDegPerSec`、`bAllowBackwardSlowdown`、`MinForwardSpeedRatio`。 |
| `FPairedMovementSyncState` | `FMoverDataStructBase` | 持久化同步状态（支持复制、插值、回滚）：`SessionId`、`Role`、`GroundModeName`、`AirModeName`、`ExitModeName`、`StartSimTimeMs`、`ExpirationSimTimeMs`、`TravelDirection`、首帧兜底锚点快照及 `Params`。通过模式名称字段支持不同技能复用同一底座驱动任意自定义 MovementMode。 |
| `FPairedMovementControlEffect` | `FInstantMovementEffect` | 权威端同帧下发的启停控制效果（`bEndSession = false/true`），通过 `UNetworkPhysicsComponent::EnqueueScheduledActionAtFrame_External`（联网）或本地队列（单机）提交。 |
| `FPairedMovementActivationTargetData` | `FGameplayAbilityTargetData` | 客户端激活时上报本地已 Finalize 的物理帧号 `TargetServerFrame`，供服务端对齐帧后选人。 |
| `PairedMovementMath` | 命名空间纯函数 | 1. `ComputeControlledHorizontalStep`：基于当前水平航向 `TravelDirection`、`MoveInputWorld` 与 `PlayerControlRatio (0.2)` 计算本步新航向与水平推进速度（支持确定性回滚与单测）；<br>2. `ComputeFollowerAnchor`：按 Leader 位姿、是否同帧已 Tick 补偿及相对偏移/偏角计算 Follower 本帧期望锚点与朝向。 |

### 4.2 ChaosMover 仿真与后端（`PairedMovementSimulation.h/.cpp`）

| 符号 | 基类 | 职责 |
|---|---|---|
| `UPairedMovementBackendComponent` | `UYanChaosMoverBackendComponent` | 挂在支持配对移动的 Pawn 的 `MoverComponent::BackendClass`，绑定 `UPairedMovementInnerBackend`。 |
| `UPairedMovementInnerBackend` | `UYanChaosMoverBackend` | 1. `InitSimulation` 自动将 `FPairedMovementSyncState` 注册进 `PersistentSyncStateDataTypes`；<br>2. `ConsumeOutputData` 在 GT 缓存当前配对状态；<br>3. `ProduceInputData` 在 GT 将同世界同 `SessionId` 的搭档 Actor 写入 `LocalSimInput.CollisionQueryParams` 忽略列表（杜绝 PT 修改 `LocalSimInput` 的线程违规，同时避免地面扫描误扫到搭档胶囊）。 |
| `UPairedMovementSimulation` | `UYanChaosMoverSimulation` | 1. 按 `Chaos::FPhysicsSolver*` 登记同 Solver 活跃仿真；<br>2. `DoSimulationTick` 末将活跃 Leader 的位姿写入受 `FCriticalSection` 保护的 64 帧环形历史缓冲（按 `ServerFrame` 索引，回滚重演绝不误读未来帧，也不在 `PhysicsParallelFor` 期间跨 Sim 访问 `CurrentState`）；<br>3. 提供 `TryGetLeaderState_PhysicsThread` 供 Follower 零帧差查询；<br>4. `OnModifyContacts` 在物理单线程阶段禁用同 `SessionId` 互补角色之间的胶囊接触，完整保留双方与世界墙体/地面/第三方的碰撞。 |

### 4.3 MovementMode 与地空转换（`PairedMovementModes.h/.cpp`）

| 符号 | 基类 | 职责 |
|---|---|---|
| `UChaosPairedMoveGroundMode` | `UChaosWalkingMode` | 模式名 `PairedMoveGround`；复用引擎 `UChaosCharacterWalkingExecutor` 与 `ModifyContacts` 台阶防卡机制，按 `ComputeControlledHorizontalStep` 产出水平速度并沿可站立地面切面投影，经 `GetFloorAndCheckMovement` 更新地板与贴地步进。 |
| `UChaosPairedMoveAirMode` | `UChaosFlyingMode` | 模式名 `PairedMoveAir`；复用引擎 `UChaosCharacterAirExecutor`（自动抵消物理重力），按 `ComputeControlledHorizontalStep` 产出纯水平零重力速度，同时执行 `FloorSweep_Internal` 更新黑板地面状态以支持空中遇地面自动着陆切换。 |
| `UChaosPairedFollowMode` | `UChaosFlyingMode` | 模式名 `PairedFollow`；供 Follower（B）使用，读取同 Solver Leader 实时历史位姿并经短距离防穿墙球扫钳制锚点，按追踪速度平滑收敛，同时更新黑板地面结果用于退出时落地/空中判定。 |
| `UChaosPairedMovementEnterCheck` | `UChaosMovementModeTransition` | 全局进入转换：检测到活跃 `FPairedMovementSyncState` 且当前不在目标模式时，按 `GroundModeName`/`AirModeName` 及当前接地状态自动路由至对应模式。 |
| `UChaosPairedGroundToAirCheck` | `UChaosMovementModeTransition` | 挂于 `PairedMoveGround`：地面支撑超出 `MaxStepHeight` 时同帧切入 `SyncState.AirModeName`。 |
| `UChaosPairedAirToGroundCheck` | `UChaosMovementModeTransition` | 挂于 `PairedMoveAir`：下方检测到可站立地面且距离在 `ExpectedFloorDistance + LandingTolerance`（默认 `8cm`，与 `MaxStepHeight` 构成天然防抖迟滞带）内时同帧切入 `SyncState.GroundModeName`。 |
| `UChaosPairedMovementExitCheck` | `UChaosMovementModeTransition` | 挂于上述三个模式：当 `FPairedMovementSyncState` 失效或超时时，按黑板 `LastFloorResult` 切回 `ExitModeName`（默认自动选 `Walking` / `Falling`）。 |

### 4.4 CAS 适配与技能编排（`PairedSceneActorComponent.h/.cpp`、`GameplayAbility_PairedMovement.h/.cpp`）

| 符号 | 基类 | 职责 |
|---|---|---|
| `UPairedSceneActorComponent` | `UContextualAnimSceneActorComponent` | 1. 提供静态方法 `ComputeRelativeOffsetFromSceneAsset` 从任意双人 CAS 首帧 `MeshToScene`/Root 变换自动推导 B 相对 A 的偏移与朝向偏角；<br>2. 提供 `StartPairedContextualAnimScene` / `StopPairedContextualAnimScene` 并复制极简门控状态（SceneId / PairedSessionId / bLoopAnimation）；<br>3. 客户端 `OnRep_Bindings` 轮询等待双方 Mover 同步状态激活匹配 `PairedSessionId` 后起播 CAS；<br>4. 起播禁用蒙太奇自身 RootMotion、断开 `MontageSync`、置满权重，按需循环维持；离场 `0.05s` 短混出停止。 |
| `UPairedMovementTargetingFilter` | `UTargetingFilterTask_BasicFilterTemplate` | 通用双人选人过滤器：校验前方扇区、距离、高度差、存活、视线及未处于活跃配对/CAS 状态（含远端客户端权威延迟宽限）。 |
| `UGameplayAbility_PairedMovement` | `UYanGameplayAbility` | 单一自包含技能基类：配置 `SceneAsset`、`TargetingPreset`、双方 `Ground/Air/Exit` MovementMode 名称、`bLoopSceneAnimation`、`bEndOnInputRelease`、`bUseSceneAuthoredRelativeOffset` 与 `MotionParams`；负责帧对齐选人、双端同帧下发 `FPairedMovementControlEffect`、启动/停止 `UPairedSceneActorComponent`、监听 `UAbilityTask_WaitInputRelease` / 最大时长 / 双方死亡或 `EndPlay` / 外部取消并幂等收尾。 |

---

## 5. C++ 与编辑器资产分工

- **C++ 层**：实现上述 4 个模块（零硬编码资产路径，零修改 `YanGameCore` 及旧 `WallDrag` 代码）。
- **编辑器资产层**（全部新建于 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/PairedMovement/`）：
  1. `B_Pawn_PairedMovement`：继承项目标准角色 Pawn，将 Mover `BackendClass` 设为 `UPairedMovementBackendComponent`，添加 `UPairedSceneActorComponent`。
  2. `MoverSet_PairedMovement`：注册 `PairedMoveGround`、`PairedMoveAir`、`PairedFollow` 与全局 `UChaosPairedMovementEnterCheck`。
  3. `IA_PairedMovement`、`IMC_PairedMovement`（默认绑定 `F` 键）、`InputConfig_PairedMovement`（映射到 `InputTag.ShinjukuShowdown.PairedMovement`）。
  4. `DA_TargetingPreset_PairedMovement`：广相球体选人 + `UPairedMovementTargetingFilter` + 按距离排序。
  5. `GA_PairedMovement`：继承 `UGameplayAbility_PairedMovement`，配置 `SceneAsset = /ShinjukuShowdown/Experiences/ExperienceDefinitions/WallDrag/CAS_WallDrag_DragStart.CAS_WallDrag_DragStart`、`TargetingPreset = DA_TargetingPreset_PairedMovement`、`MotionParams.PlayerControlRatio = 0.2f`、`bLoopSceneAnimation = true`、`bEndOnInputRelease = true`。
  6. `AbilitySet_PairedMovement`：授予 `GA_PairedMovement` 并绑定输入标签。
  7. `PawnData_PairedMovement`：绑定 `B_Pawn_PairedMovement`、输入配置、技能集与 `MoverSet_PairedMovement`（连同基础 MoverSet）。
  8. `Experience_PairedMovement`：引用 `PawnData_PairedMovement`、启用 `ShinjukuShowdown`、配置核心 ActionSet 与 `IMC_PairedMovement` 注入。

---

## 6. TDD 与验证计划

1. **先写 C++ 自动化测试**（`PairedMovementTest.cpp`）：
   - `PairedMovementMath::ComputeControlledHorizontalStep`：零输入保持 A 朝向直线推进；0.2 玩家横向输入产生受控弧线偏转（可对比 `PlayerControlRatio = 0` vs `0.2` vs `1.0`）；禁止反向刹车/掉头验证；
   - `PairedMovementMath::ComputeFollowerAnchor`：同帧已 Tick 与未 Tick 补偿一致性、相对偏移与 180° 朝向换算验证；
   - `FPairedMovementSyncState` / `FPairedMovementControlEffect`：序列化（`NetSerialize`）、回滚对齐（`ShouldReconcile`）、过期判定与激活/结束幂等性；
   - 地空转换与进入路由逻辑：`EnterCheck`（在地进 `PairedMoveGround`、在空进 `PairedMoveAir`、Follower 进 `PairedFollow`）、`GroundToAirCheck`、`AirToGroundCheck`（含迟滞带防抖）、`ExitCheck`；
   - 异步物理线程安全测试：叠加 `FFrozenGameThreadContextScope` + `FPhysicsThreadContextScope(true)` 验证 `UPairedMovementSimulation` 历史缓冲读写与回滚帧精准匹配不触发 GT Ensure；
   - `UPairedMovementTargetingFilter` 距离/扇区/高度差/重复占用过滤测试。
2. **编译与单测执行**：
   - 使用 `Build.bat YanGameEditor Win64 Development` 编译通过无错误；
   - 运行 `PairedMovement` 专项 Automation Tests 全部通过。
3. **资产生成与回读验证**：
   - 通过 `unreal-mcp-proxy` 创建并配置 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/PairedMovement/` 下全部资产，逐项保存并回读验证非空引用、编译状态、资产校验与 PrimaryAssetId 注册。
4. **PIE 实测**：交付后由用户在编辑器中加载 `Experience_PairedMovement` 执行单机及双端联机 PIE 测试。
