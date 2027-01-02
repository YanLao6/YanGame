# 通用多人回滚交互底座（RollbackInteraction）设计方案

## 1. 目标与范围

在 `ShinjukuShowdownRuntime` 中构建一套**支持多人动态选人的确定性回滚交互底座**，使 `Experience_Throw`（街霸6式普通投 + 拆投）与 `Experience_PairedMovement`（推人 + 地空切换 + 贴墙拖行 + 贴墙终结特写 + 甩飞）共用同一套底层机制：

1. **纯输入指令上传**：仅通过 `FMoverInputCmdContext` 上传精简输入结构 `FRollbackInteractionInputs`（`PressSequence` / `ActionSlot` / `HoldMask`），**零 GAS 激活 RPC、零 `TargetData`、零服务端调度延迟等待**。
2. **本地零延迟预测 + 自动回滚**：客户端按下即起手，在 Chaos 物理线程按确定性多角色快照裁决抓取/拆投/松键结束；远端输入或服务端状态到达时自动回滚重演。
3. **N 人动态选人 & 零并发数据竞争**：基于服务端分配并复制的稳定 `CombatantId` 与双缓冲 `ServerFrame - 1` 128 帧环形快照历史，彻底消除 `Chaos::PhysicsParallelFor` 跨 Sim 读取 `CurrentState` 的竞争；支持任意人数房间动态选择最近合法目标。
4. **无状态动画 / 镜头表现**：禁用 CAS 网络复制，仅将既有 CAS 资产作为只读配置表（提取 Montage 与相对偏移）；动画由 `(ServerFrame - PhaseStartFrame)` 精确 `Montage_SetPosition` 驱动，自动禁用动画自身 RootMotion 并覆写 `DisableLegIK = 1.0`；特写镜头作为同步状态的纯视图推入/回收（避开前摇误预测闪切）。
5. **确认水位权威结算**：不可逆伤害/状态 GE 不随预测触发，仅在服务端确认水位达到后按事件序号幂等提交一次。
6. **零破坏兼容**：完整保留既有 `PairedMovement` 物理模式（`PairedMoveGround/Air/Wall/Hold/Follow`）与全部现有单元测试，并顺手修复 `UThrowMoverBackend` 的 `Within = MoverComponent` Ensure 缺陷。

---

## 2. 目录与模块划分

| 路径 | 职责 |
|---|---|
| `Public/RollbackInteraction/RollbackInteractionTypes.h` + `Private/.../RollbackInteractionTypes.cpp` | 原生 Tag、动作样式与规则（`FRollbackInteractionActionRule`）、纯输入结构（`FRollbackInteractionInputs`）、可复制同步状态（`FRollbackInteractionSyncState`）、GT→PT 本地输入载荷（`FRollbackInteractionLocalSimInput`）与纯函数确定性 N 人裁决器 `RollbackInteraction::StepWorld`。 |
| `Public/RollbackInteraction/RollbackInteractionSimulation.h` + `Private/.../RollbackInteractionSimulation.cpp` | `URollbackInteractionBackendComponent` / `URollbackInteractionInnerBackend`（继承 `UPairedMovementInnerBackend`）、`URollbackInteractionSimulation`（继承 `UPairedMovementSimulation`，维护 128 帧双缓冲快照、同 Solver 确定性世界步进、与 `FPairedMovementSyncState` 同帧桥接、以及动态搭档碰撞屏蔽）、`UChaosRollbackThrowMode`（`RollbackThrow` 物理模式）。 |
| `Public/RollbackInteraction/RollbackInteractionComponent.h` + `Private/.../RollbackInteractionComponent.cpp` | 挂在 Pawn 上的通用回滚交互组件（实现 `IMoverInputProducerInterface`）：负责复制稳定 `CombatantId`、按槽位管理动作配置（规则 + 只读 CAS 资产/蒙太奇/镜头/伤害 GE）、输出 `FRollbackInteractionInputs`、无状态按帧驱动 Montage/LegIK/VisualTilt/GameplayCamera，以及权威端确认水位 GE 结算。 |
| `Public/RollbackInteraction/GameplayAbility_RollbackInteractionInput.h` + `Private/.../GameplayAbility_RollbackInteractionInput.cpp` | `LocalOnly` 零 RPC 输入壳技能（继承 `UMoverInputAbility`），把 EnhancedInput 按下/松开转发给 `URollbackInteractionComponent` 对应槽位。 |
| `Private/Tests/RollbackInteractionTest.cpp` | 覆盖多角色动态选人、线程顺序无关性、投技/拆投/迟到拆投回滚、PairedCarry 预测抓取/松键进入贴墙终结/退出甩飞、序列化与 `ShouldReconcile`、以及异步物理线程安全与确认水位结算的全套自动化测试。 |

---

## 3. 核心状态机与数据流

```mermaid
flowchart TB
    Input["EnhancedInput (E / F)<br/>UGameplayAbility_RollbackInteractionInput (LocalOnly, 零 RPC)"] --> Comp["URollbackInteractionComponent<br/>(IMoverInputProducerInterface)"]
    Comp -->|"FRollbackInteractionInputs<br/>(PressSequence / ActionSlot / HoldMask)"| Mover["ChaosMover + NetworkPhysicsComponent<br/>(仅上传输入指令 + SimProxy Resimulation)"]
    Mover --> Sim["URollbackInteractionSimulation<br/>128 帧 F-1 不可变快照 + StepWorld(N 人确定性裁决)"]
    Sim -->|"Style = Throw"| ThrowMode["UChaosRollbackThrowMode<br/>起手 / 持有拆投窗 / 投出弧线 / 拆投弹开"]
    Sim -->|"Style = PairedCarry"| Bridge["同帧写入/更新 FPairedMovementSyncState<br/>复用 PairedMoveGround / Air / Wall / Hold / Follow"]
    Sim -->|"ConsumeOutputData (GT)"| Pres["URollbackInteractionComponent::ConsumeOutput<br/>1. 无状态 Montage_SetPosition + DisableLegIK<br/>2. 3D 视觉倾角 + 导演特写纯视图<br/>3. 权威端按确认水位幂等提交 GE"]
```

### 3.1 关键设计决策

1. **双缓冲 `ServerFrame - 1` 消除并行竞争**：
   - 每个 `URollbackInteractionSimulation` 仅在自身 `DoSimulationTick(F)` 末将自身帧末位姿、状态与本帧消费的输入写入自身 `CombatantHistory[F & 127]`；并在 `OnSimulationRollback(F_rewind)` 时将回滚后的帧初状态写入 `CombatantHistory[(F_rewind - 1) & 127]` 并递增 Solver 的 `RollbackEpoch`。
   - `OnPreSimulationTick(F)` 阶段，同 Solver 首个到达的线程在锁内收集所有角色不可变的 `F - 1` 快照，按 `CombatantId` 升序排列后执行一次 `RollbackInteraction::StepWorld(F, ...)` 并缓存结果；其余线程直接读取缓存结果，**全程零跨 Sim `CurrentState` 读写**。
2. **双样式统一状态机**：
   - `ERollbackInteractionStyle::Throw`：`Idle -> Startup -> Active -> Holding(TechFrames 拆投窗) -> Throwing -> Recovery -> Idle`（抓空进 `WhiffRecovery`，同帧互抓或拆投窗按投进 `TechRecovery` 并向反方向弹开）。
   - `ERollbackInteractionStyle::PairedCarry`：`Idle -> Startup -> Active -> PairedActive`（同帧建立 `FPairedMovementSyncState` 进入既有 `PairedMoveGround/Air/Wall + PairedFollow`）；主导方松开 `HoldMask`、超时或离墙结束时，若处于贴墙且启用终结则同帧进入 `PairedFinish`（`WallFinish` 悬停特写），播完后双端同帧退出并按 `FollowerLaunchParams` 甩飞跟随方。
3. **NetworkPhysics 专项配置**：
   - 新建独立 `DA_RollbackInteractionNetworkPhysicsSettings`（继承/复制自 `BaseCharacterNetworkPhysicsSettings_DA`），开启 `bOverrideSimProxyRepMode = Resimulation`、`bCompareStateToTriggerRewind = true`、`bCompareStateToTriggerRewindIncludeSimProxies = true`、`bTriggerResimOnInputReceive = true`、`redundantInputs = 3`、`redundantRemoteInputs = 2`，确保无位移前摇/拆投阶段的状态与输入分叉都能第一时间回滚。

---

## 4. 编辑器资产接线清单（零硬编码路径）

1. **通用资产（`/ShinjukuShowdown/Experiences/ExperienceDefinitions/Throw/` 与 `PairedMovement/`）**：
   - `DA_RollbackInteractionNetworkPhysicsSettings`：开启上述回滚比对与输入触发重模拟开关。
   - `B_RollbackInteractionMoverComponent`：`BackendClass = URollbackInteractionBackendComponent`。
   - `MoverSet_RollbackInteraction`：包含 `RollbackThrow`（`UChaosRollbackThrowMode`）、`PairedMoveGround`、`PairedMoveAir`、`PairedMoveWall`、`PairedHold`、`PairedFollow` 与全局 `UChaosPairedMovementEnterCheck`。
2. **`Experience_Throw` 升级**：
   - `GA_Throw_RollbackInput`（继承 `UGameplayAbility_RollbackInteractionInput`，`ActionSlot = 0`），替换 `Experience_Throw` 的 `AbilitiesList`（仍绑定 `InputTag.Interact`）。
   - `B_Pawn_ThrowRollback`（基于 `B_Pawn_PairedMovement`）：挂载 `B_RollbackInteractionMoverComponent`、`DA_RollbackInteractionNetworkPhysicsSettings` 与 `URollbackInteractionComponent`（槽位 0 配置为 `Throw`，引用只读 `CAS_Throw` 自动提取 `Paired_PressUpThrow_Att_Montage` / `Paired_PressUpThrow_Vic_Montage` 与偏移）。
   - 更新 `PawnData_Test`（或 `Experience_Throw` 的 `DefaultPawnData`）指向该回滚 Pawn 与 `MoverSet_RollbackInteraction` + `MoverSet_Test`。
3. **`Experience_PairedMovement` 升级**：
   - `GA_PairedMovement_RollbackInput`（继承 `UGameplayAbility_RollbackInteractionInput`，`ActionSlot = 0`），替换 `AbilitySet_PairedMovement` 中的原 `GA_PairedMovement`（仍绑定 `InputTag.ShinjukuShowdown.PairedMovement` / `F` 键）。
   - 更新 `B_Pawn_PairedMovement`：使用 `B_RollbackInteractionMoverComponent`、`DA_RollbackInteractionNetworkPhysicsSettings`，挂载 `URollbackInteractionComponent`（槽位 0 配置为 `PairedCarry`，引用 `CAS_WallDrag_DragStart`、`CAS_WallDrag_DragLoop_Left/Right`、`CAS_WallDrag_DragEnd_Left/Right`、`Camera.Shot.ShinjukuShowdown.PairedMovement.WallFinish` 与原有 `MotionParams`），并更新 `MoverSet_PairedMovement` 包含 `RollbackThrow`。
