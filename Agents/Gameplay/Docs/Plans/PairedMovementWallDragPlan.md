# PairedMovement 推墙切换 CAS 与墙面受控移动设计方案

## 1. 目标与已确认规则

在现有 [PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/GameplayAbility_PairedMovement.h) 系统与 [Experience_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/PairedMovement/Experience_PairedMovement.uasset) 中新增**推墙吸附与沿墙拖行**能力：

- **撞墙触发与左右手判定**：A 推 B 撞到竖直/陡峭墙面时，按撞墙入射角（正面直撞回退到 A 的移动输入 / 控制器朝向，默认左墙）确定墙体位于 A 左侧（`LeftWall`）或右侧（`RightWall`），将双人 CAS 切换为对应资产：
  - `LeftWall`（左手推 B 摁左墙）：`CAS_WallDrag_DragEnd_Left`（B 相对 A 偏移 `(-3.2, -41.4, 0)`，偏角 `0°`）
  - `RightWall`（右手推 B 摁右墙）：`CAS_WallDrag_DragEnd_Right`（B 相对 A 偏移 `(-3.2, +41.4, 0)`，偏角 `0°`）
- **墙面操控（平地左右 → 墙面上下偏转）**：进入贴墙推进后，A 沿当前墙侧切线持续前进，A 原有的平地左右转向输入（A/D）映射为**墙面切平面内的斜向上/斜向下偏转**（向墙侧输入向上偏转、离墙侧输入向下偏转，受最大俯仰角限制，禁止反向掉头，提供可配置反转开关）。
- **动画循环与速率**：循环维持 `CAS_WallDrag_DragEnd_Left` / `Right` 播放并保持原资产蒙太奇速率，直至松开按键、达到会话总时长或离开墙面。
- **离墙恢复与曲面贴合**：共用本次会话总时长（不重置）；物理线程每帧实时探测墙法线平滑贴合弧面与平缓折角墙；滑出墙体尽头或遇到超角内凹死角墙时自动切回常规 PairedMovement（恢复 `CAS_WallDrag_DragStart` 与地面/空中水平推进）。

---

## 2. 状态流转与同步链路

```mermaid
flowchart LR
    Free["PairedMoveGround / PairedMoveAir<br/>WallState = None<br/>CAS_WallDrag_DragStart"]
    Wall["PairedMoveWall (UChaosPairedMoveWallMode)<br/>WallState = LeftWall / RightWall<br/>CAS_WallDrag_DragEnd_Left / Right"]
    Exit["ExitMode (Walking / Falling)<br/>会话结束 / 离场"]

    Free -->|"UChaosPairedToWallCheck<br/>前探命中墙面 -> FPairedMovementWallStateEffect"| Wall
    Wall -->|"UChaosPairedWallToFreeCheck<br/>断墙超宽限帧 / 锐角内凹墙 -> 清空 WallState"| Free
    Free -->|"UChaosPairedMovementExitCheck"| Exit
    Wall -->|"UChaosPairedMovementExitCheck"| Exit
```

- **物理线程驱动状态切换**：与现有 `Ground <-> Air` 保持一致，`Free <-> Wall` 切换完全在 ChaosMover 物理线程内通过 `UChaosPairedToWallCheck` / `UChaosPairedWallToFreeCheck` + 内部回滚感知 `FPairedMovementWallStateEffect` 同帧完成，服务端与客户端零额外 RPC、零回滚。
- **主从物理耦合（B 紧贴墙面、A 居外侧）**：`UChaosPairedMoveWallMode` 维护 A 距墙外法线距离 $d_A = R + \text{Clearance} + |Y_{\text{wallOffset}}|$，使 B 的跟随锚点正好落在 $d_B = R + \text{Clearance}$ 贴墙无穿透且不与 A 重叠。
- **权威同步热切 CAS**：服务端 [UGameplayAbility_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/PairedMovement/GameplayAbility_PairedMovement.cpp) 在 `OnActiveLeaderMoverPostFinalize` 观测到 `FPairedMovementSyncState::WallState` 变化时，调用 [UPairedSceneActorComponent](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedSceneActorComponent.h) 的会话内热切接口同步更新全端 CAS。

---

## 3. 新增与升级的类、结构体职责

### 3.1 数据契约与纯数学（[PairedMovementTypes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementTypes.h) / `.cpp`）

| 符号 | 变动类型 | 职责 |
|---|---|---|
| `PairedMovementTags::Mover_ShinjukuShowdown_PairedMovement_Wall` | 新增 Tag | 标识主导方当前处于贴墙协同推进模式。 |
| `EPairedWallState` | 新增 `UENUM` | `None`、`LeftWall`、`RightWall`，表达当前贴墙侧方位。 |
| `FPairedWallDragParams` | 新增 `USTRUCT` | 嵌入 `FPairedMovementMotionParams` 的纯值贴墙参数（随效果复制入同步状态，物理线程零 UObject 访问）：`bEnableWallDrag`、`WallDetectDistanceCm`、`WallProbeRadiusCm`、`WallMaxNormalZ`、`WallMaxApproachDot`、`WallSpeed`、`WallControlRatio`、`WallControlAcceleration`、`MaxWallPitchDegrees`、`WallStandOffClearanceCm`、`WallStandOffCorrectionSpeed`、`WallMaintainProbeExtraCm`、`MaxWallTurnDegreesPerStep`、`WallLoseContactGraceFrames`、`WallReenterCooldownFrames`、`bInvertWallVerticalSteer`、以及左右墙各自跟随偏移与偏角（`LeftWallFollowerOffset/YawDegrees`、`RightWallFollowerOffset/YawDegrees`）。 |
| `FPairedMovementSyncState` | 扩展 | 新增 `WallModeName`、`WallState`、`WallNormal`、`WallLoseContactFrames`、`WallReenterCooldownFrames`（完整接入 `NetSerialize` / `ShouldReconcile` / `Clear`）；`TravelDirection` 升级为 3D 单位向量（平地/空中 Z=0，贴墙时为墙面切向量）。 |
| `FPairedMovementControlEffect` | 扩展 | 新增 `WallModeName` 写入同步状态。 |
| `FPairedMovementWallStateEffect` | 新增 `FInstantMovementEffect` | 物理线程转换器内部入队（`bShouldRollBack = true`）的瞬时状态变更效果，用于在同物理帧无空窗写入/清除 `WallState`、`WallNormal`、`TravelDirection`、`WallLoseContactFrames` 与 `WallReenterCooldownFrames`。 |
| `PairedMovementMath` | 基础升级 | 新增确定性纯函数（零 World/Actor 依赖）：<br>1. `IsWallSurfaceNormal`：判定命中法线是否为墙面；<br>2. `ResolveWallImpact`：按入射方向/输入/朝向裁决 `LeftWall`/`RightWall` 与初始沿墙切向；<br>3. `ComputeWallControlledStep`：将 A 的左右控制输入映射为墙面内上下偏转（含 `MaxWallPitchDegrees` 钳制与曲面法线重投影）；<br>4. 扩展 `ComputeFollowerAnchor`：按 `EPairedWallState` 自动选取常规或左/右墙相对偏移与偏角，并支持 3D `LeaderVelocity` 同步高度跟随。 |

### 3.2 物理仿真与历史缓冲（[PairedMovementSimulation.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementSimulation.h) / `.cpp`）

| 符号 | 变动类型 | 职责 |
|---|---|---|
| `UPairedMovementSimulation` | 基础升级 | 1. 环形历史快照 `FLeaderFrameSnapshot` 扩展 `WallState` 与 `WallNormal`，使 `UChaosPairedFollowMode` 读取 `CurrentServerFrame - 1` 时零竞态同步切换贴墙编队锚点与朝向；<br>2. `DoSimulationTick` 与 `OnSimulationRollback` 同步维护 `WallModeName` 及 `WallState`/`WallNormal`/计数器，保证网络回滚与 closest-state 恢复不丢失贴墙态。 |

### 3.3 墙面移动模式与双向转换（[PairedMovementModes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementModes.h) / `.cpp`）

| 符号 | 变动类型 | 职责 |
|---|---|---|
| `FPairedWallProbeResult` | 内部结构 | 仅在同子步内由 `GenerateMove` 写入黑板、供同子步 `Evaluate` 与 `SimulationTick` 消费的临时墙面探测结果（不跨帧依赖，不破坏回滚）。 |
| `UChaosPairedMoveWallMode` | 新增 Mode（继承 `UChaosFlyingMode`） | 模式名 `PairedMoveWall`；移除 `Mover_IsInAir`/`Mover_IsFlying` 防 ABP 误切 `Falling`；每帧探测侧向墙面（追踪弧面/折角法线）与前方死角墙，调用 `ComputeWallControlledStep` 计算沿墙斜向速度并叠加外法线 Stand-off 距离校正，触地时钳制不向下钻地，刷新地面黑板；挂接 `ExitCheck` 与 `WallToFreeCheck`。 |
| `UChaosPairedToWallCheck` | 新增 Transition | 挂于 `PairedMoveGround` 与 `PairedMoveAir`（位于 `ExitCheck` 之后、`GroundToAir`/`AirToGround` 之前）；前向球扫检测墙面，经 `ResolveWallImpact` 裁决左右墙并在 `Trigger` 同帧入队 `FPairedMovementWallStateEffect` 切入 `WallModeName`。 |
| `UChaosPairedWallToFreeCheck` | 新增 Transition | 挂于 `PairedMoveWall`；当遇到超角内凹死角墙或连续失墙达到 `WallLoseContactGraceFrames` 时，在 `Trigger` 同帧入队清除效果（水平化 `TravelDirection` + 写入重入冷却）并按脚下地面状态切回 `GroundModeName` 或 `AirModeName`。 |
| `UChaosPairedMovementEnterCheck` / `Ground` / `Air` / `Follow` | 升级 | `EnterCheck` 识别 `WallModeName` 防重复触发；`Ground`/`Air` 每步递减 `WallReenterCooldownFrames`；`Follow` 消费 Leader 历史快照的 `WallState` 动态切换编队偏移与偏角。 |

### 3.4 会话内热切 CAS 与技能编排（[PairedSceneActorComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedSceneActorComponent.h)、[GameplayAbility_PairedMovement.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/GameplayAbility_PairedMovement.h)）

| 符号 | 变动类型 | 职责 |
|---|---|---|
| `UPairedSceneActorComponent` | 基础升级 | 新增 `SwitchPairedContextualAnimScene` 与 `IsSwitchingPairedScene()`；通过 `bIsSwitchingPairedScene` 保护旧场景 `LeaveScene`/`OnLeaveScene`，避免热切时误清 `ReplicatedPaired*` 门控元数据、误清会话帧窗或触发误判退场；客户端 `OnRep_Bindings` 支持同会话连续热切。 |
| `UGameplayAbility_PairedMovement` | 扩展 | 新增蓝图配置属性（C++ 零硬编码路径）：`LeaderWallModeName`（默认 `PairedMoveWall`）、`LeftWallSceneAsset`、`RightWallSceneAsset`；启动会话时从左/右墙 CAS 自动推导 `LeftWallFollowerOffset/Yaw` 与 `RightWallFollowerOffset/Yaw` 写入 `MotionParams.WallParams`；在 `OnActiveLeaderMoverPostFinalize` 监听 `WallState` 变化并驱动热切 CAS；`OnLeaderLeftScene` 忽略热切期间的旧场景离场回调。 |

---

## 4. 编辑器资产配置范围（经 Live Unreal MCP）

1. [MoverSet_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/PairedMovement/MoverSet_PairedMovement.uasset)：在 `MovementModes` 中注册 `PairedMoveWall`（`UChaosPairedMoveWallMode` 实例）。
2. [GA_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/PairedMovement/GA_PairedMovement.uasset)：
   - `LeaderWallModeName = PairedMoveWall`
   - `LeftWallSceneAsset = /ShinjukuShowdown/Experiences/ExperienceDefinitions/WallDrag/CAS_WallDrag_DragEnd_Left.CAS_WallDrag_DragEnd_Left`
   - `RightWallSceneAsset = /ShinjukuShowdown/Experiences/ExperienceDefinitions/WallDrag/CAS_WallDrag_DragEnd_Right.CAS_WallDrag_DragEnd_Right`
   - `MotionParams.WallParams.bEnableWallDrag = true`
3. 保存后回读校验上述属性与 [Experience_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/PairedMovement/Experience_PairedMovement.uasset) 引用完整性，并执行 `AssetToolset.ValidateAssets`。

---

## 5. TDD 与验证计划

在 [PairedMovementTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/PairedMovementTest.cpp) 中先编写单元测试再实现功能：

1. **墙面分类与左右墙裁决测试**：验证斜撞左墙/右墙、正面直撞回退输入/朝向/默认左墙、平地/天花板法线拒绝、背离墙面拒绝。
2. **墙面受控偏转数学测试**：验证左墙（A 上 / D 下）与右墙（D 上 / A 下）、`bInvertWallVerticalSteer`、最大俯仰角钳制、零输入保持当前斜向、法线旋转后自动曲面贴合、且始终保持与墙法线正交不掉头。
3. **墙面编队与跟随锚点测试**：验证由 `CAS_WallDrag_DragEnd_Left` / `Right` 首帧变换推导 `(-3.2, ∓41.4, 0), Yaw=0°`，并验证 `ComputeFollowerAnchor` 在 `None` / `LeftWall` / `RightWall` 三态下的锚点与 3D 高度同步。
4. **同步状态与墙态效果测试**：验证 `FPairedMovementSyncState` 新增墙面字段的 `NetSerialize` / `ShouldReconcile` / `Clear` 与 `FPairedMovementWallStateEffect` 写入/清除，以及 `EnterCheck` 对 `WallModeName` 的不重复切入保护与 `UPairedMovementSimulation` 物理线程快照读写。
5. **构建与验证**：使用 `Build.bat YanGameEditor Win64 Development` 编译通过，运行 `YanGame.ShinjukuShowdown.PairedMovement` 全部自动化测试，完成资产配置与回读校验；最终 PIE 实测交付用户验证。
