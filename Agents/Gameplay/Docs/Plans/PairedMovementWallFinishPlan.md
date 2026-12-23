# PairedMovement 贴墙终结 CAS、特写镜头与延迟甩飞设计方案

## 1. 目标与已确认规则

在现有 [PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/GameplayAbility_PairedMovement.h) 贴墙推进系统（见 [PairedMovementWallDragPlan.md](file:///E:/UnrealEngine/Projecties/YanGame/Agents/Gameplay/Docs/Plans/PairedMovementWallDragPlan.md)）基础上，新增**贴墙终结演出阶段（`WallFinish`）**：

- **左/右墙 CAS 分工（已确认）**：
  - 贴墙推进循环槽位改为 `CAS_WallDrag_DragLoop_Left` / `CAS_WallDrag_DragLoop_Right`（1.0x 循环）；
  - 墙上结束终结槽位配置为 `CAS_WallDrag_DragEnd_Left`（左墙镜像）与 `CAS_WallDrag_DragEnd_Right`（右墙，均为 0.5s 单次播放），任一侧留空时自动回退另一侧。
- **触发条件（已确认）**：
  - 仅在仍处于贴墙接触（`WallState != None`）时因 **A 松开技能键** 或 **达到 `MaxDurationSeconds` 自然超时** 结束触发 `WallFinish`；
  - 滑出墙尽头或遇锐角死角失墙（`UChaosPairedWallToFreeCheck`）维持直接结束并甩飞 B，不进终结特写。
- **终结期运动与延迟甩飞（已确认）**：
  - 播放终结 CAS（0.5s）期间，A 与 B **原地贴墙无重力悬停锁位**（速度归零、不掉落、保持进入终结前的 3D 视觉倾角与双人贴墙偏移）；
  - 冻结保存进入终结前的 `TravelDirection`、`CurrentSpeed`、`WallState`、`WallNormal`；待终结 CAS 播完恢复镜头的同一物理帧，再真正退出配对模式并按冻结末态把 B 甩出（A 同步按 `LeaderExitVelocityScale` 退出）。
- **特写镜头（已确认，参考漫画构图）**：
  - A 与 B 双方同步切入同一导演特写机位（[UDirectedShotCameraNode](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameplay/Public/Hero/HeroCamera.h#L172-L234)），CAS 播完后双方同步恢复原视角（期间强制 `ForceThirdPerson`，回收后自动还原各自 1P/3P 偏好）。
  - 构图基准（`LeftWall` 与漫画同侧，A 居左前景低仰近景、B 居右中景被摁墙拖拽；`RightWall` 沿 `ShotScalarParam` 自动水平镜像）：
    - `LocalCameraOffset = (175, -62, 22)`（`LeftWall` `Scalar=-1` 落于开放侧 `+62cm`，防穿墙；距 A 头部约 `140cm`）
    - `LookAtOffset = (18, -6, 30)`、`TargetBlendAlpha = 0.45`
    - `DutchRollDegrees = +12.0°`（UE `Roll < 0` 使世界右倾下沉，故 `LeftWall` `Scalar=-1` 输出 `-12°` 与漫画顶梁右斜构图一致，`RightWall` 输出 `+12°` 对称）
    - `FieldOfView = 55°`、`EnterBlendTime = 0.06s`、`ExitBlendTime = 0.18s`、`CollisionProbeRadius = 12cm`

---

## 2. 状态流转与多端同步链路

```mermaid
flowchart LR
    ActiveWall["PairedMoveWall / PairedFollow<br/>Phase = Active<br/>CAS_WallDrag_DragLoop_L/R"]
    WallFinish["PairedMoveWall / PairedFollow<br/>Phase = WallFinish (悬停锁位 0.5s)<br/>CAS_WallDrag_DragEnd_L/R + 双方特写镜头"]
    Exit["ExitMode (Walking / Falling)<br/>恢复镜头 + 按冻结末速甩出 B"]

    ActiveWall -->|"A 贴墙松键: ControlEffect(bEnterWallFinish)<br/>或贴墙自然超时: 物理线程同帧晋升"| WallFinish
    ActiveWall -->|"滑出墙尽头 / 锐角死角<br/>(WallToFreeCheck)"| Exit
    WallFinish -->|"ExpirationServerFrame 到期<br/>(CAS 播完同帧)"| Exit
```

- **物理层零新增 MovementMode、零回滚**：`WallFinish` 作为 `FPairedMovementSyncState::Phase` 子阶段直接复用现有 `PairedMoveWall`（无重力 `AirExecutor`）与 `PairedFollow`，无需修改 `MoverSet_PairedMovement` 注册表。
  - **松键路径**：服务端 `OnInputReleased` 检测到 Leader 处于贴墙 `Active` 态且启用终结演出时，向双端同帧下发 `FPairedMovementControlEffect{ bEnterWallFinish = true }`；若到达目标帧时 Leader 已离墙，则幂等退化为常规 `bEndSession`。
  - **超时路径**：`UChaosPairedMoveWallMode::SimulationTick` 与 `UChaosPairedFollowMode::SimulationTick` 在 `Active` 最后一帧（`NextFrame >= ExpirationServerFrame`）确定性晋升为 `Phase = WallFinish` 并延长 `ExpirationServerFrame += WallFinishDurationFrames`（`ExitCheck` 为 Follower 交叉检查 Leader 上帧快照防 1 帧边界错拍）。
- **动画与镜头双端零延迟同帧驱动**：[UPairedSceneActorComponent](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedSceneActorComponent.h) 随会话复制终结 CAS 资产表与特写镜头标签，并预加载终结蒙太奇；客户端与服务端在 `OnMoverPostFinalize` 观测到 `Phase == WallFinish` 同帧本地热切非循环终结 CAS（禁用提前 `AutoBlendOut` 防收尾 0.08s 闪回待机）并同步向自身 [UCameraStateComponent](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameplay/Public/Camera/CameraStateComponent.h) 压入 `bLocalOnly = true` 的 `Main` 层特写（`AnchorActor = Leader`、`FocusTarget = Follower`、`ScalarParam = Left:-1 / Right:+1`）；在退出/回滚/离场/`EndPlay` 时对称回收，消除网络 RTT 导致的镜头迟到或滞留。

---

## 3. 类与结构体职责变更（基础架构升级 + 技能扩展）

### 3.1 数据契约与纯数学（[PairedMovementTypes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementTypes.h) / `.cpp`）

| 符号 | 变动 | 职责 |
|---|---|---|
| `PairedMovementTags::Camera_Shot_ShinjukuShowdown_PairedMovement_WallFinish` | 新增 Tag | 标识双人协同贴墙终结特写运镜目录条目。 |
| `EPairedMovementPhase` | 新增 `UENUM` | `Active`（推进/贴墙滑行）与 `WallFinish`（贴墙终结悬停锁位演出）。 |
| `FPairedWallDragParams` | 扩展 | 新增 `bEnableWallFinish = true` 与 `WallFinishDurationSeconds = 0.5f`（随控制效果同步进入物理线程，接入 `NetSerialize` / `operator==`）。 |
| `FPairedMovementSyncState` | 扩展 | 新增 `Phase` 与 `WallFinishStartServerFrame`（接入 `NetSerialize` / `ShouldReconcile` / `Clear`）；新增 `IsInWallFinish()` 与 `TryPromoteToWallFinish(...)` 确定性状态晋升纯方法（供超时路径与 `ControlEffect` 复用，不重复计算帧长）。 |
| `FPairedMovementControlEffect` | 扩展 | 新增 `bEnterWallFinish` 与 `WallFinishDurationSeconds`；到达同步帧时在贴墙 `Active` 态晋升为 `WallFinish` 并清零当前物理速度（保留 `TravelDirection`/`CurrentSpeed`/`WallState`/`WallNormal` 供终结后甩飞），非贴墙时安全退化为 `bEndSession`，已在 `WallFinish` 时幂等返回 `false`。 |
| `PairedMovementMath` | 基础升级 | 1. 新增 `GetCameraWallSideSign(EPairedWallState)`（`LeftWall -> -1.0f`、`RightWall -> +1.0f`）；<br>2. 扩展 `ComputeFollowerAnchor` 支持 `bLeaderStationary`（`WallFinish` 悬停期跳过 `FallbackSpeed` 前向外推，消除 B 相对 A 的 20cm 漂移）。 |

### 3.2 物理仿真与移动模式（[PairedMovementSimulation.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementSimulation.h)、[PairedMovementModes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementModes.h)）

| 符号 | 变动 | 职责 |
|---|---|---|
| `UPairedMovementSimulation` | 基础升级 | 1. 环形快照 `FLeaderFrameSnapshot` 扩展 `Phase` 与 `ExpirationServerFrame`；<br>2. `DoSimulationTick` 维护 `ConfirmedSession.ExpirationServerFrame` 随 `WallFinish` 延长并同步回滚记录，支持 `WallFinish` 内回滚不断线、回滚至终结前自动重演。 |
| `UChaosPairedMoveWallMode` | 扩展 | `Phase == WallFinish` 时：`GenerateMove` 输出零线速度与零角速度（无重力悬停锁位、仍刷新地面黑板）；`SimulationTick` 冻结 `TravelDirection`/`CurrentSpeed`/`WallState`/`WallNormal` 不再演化；`Phase == Active` 到达最后一物理帧且启用终结时调用 `TryPromoteToWallFinish` 自动切入 `WallFinish`。 |
| `UChaosPairedWallToFreeCheck` | 扩展 | `Phase == WallFinish` 时返回 `NoTransition`，避免悬停期因探测抖动提前中断演出；`Active` 期失墙/死角仍直接走 `bEndSessionOnWallExit` 甩出。 |
| `UChaosPairedFollowMode` & `UChaosPairedMovementExitCheck` | 扩展 | 1. `FollowMode` 读取 Leader 快照的 `Phase` 与 `ExpirationServerFrame`，在 `WallFinish` 期间以 `bLeaderStationary = true` 刚性锁位对齐并保持冻结的甩飞速度/方向/墙法线；<br>2. `ExitCheck` 为 Follower 校验 Leader 上帧是否已进入 `WallFinish` 防止 `Active` 末帧误退出；`WallFinish` 到期帧触发 `CleanupEffect` 按冻结末态计算 `ComputeFollowerExitLaunchVelocity` 正式甩出 B。 |

### 3.3 CAS 适配与技能编排（[PairedSceneActorComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedSceneActorComponent.h)、[GameplayAbility_PairedMovement.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/GameplayAbility_PairedMovement.h)）

| 符号 | 变动 | 职责 |
|---|---|---|
| `UPairedSceneActorComponent` | 基础升级 | 1. 新增按 `(WallState, Phase)` 解析的 `ResolvePairedSceneAssetForState` 及静态时长计算 `ComputeSceneEffectiveDurationSeconds`；<br>2. 扩展会话复制表：新增 `ReplicatedLeftWallFinishSceneAsset`、`ReplicatedRightWallFinishSceneAsset`、`ReplicatedWallFinishCameraShotTag`、`ReplicatedWallFinishCameraShotPriority`、`bReplicatedApplyWallFinishCameraToFollower`，并将终结蒙太奇纳入 `PreloadWallSceneAnimations`；<br>3. `WallFinish` 切换时以**非循环单次播完**配置蒙太奇且关闭 `bEnableAutoBlendOut`、`CanLeaveScene` 在会话活跃期保持场景直至 `ExpirationServerFrame` 离场；<br>4. 新增对称镜头管理 `SyncWallFinishCameraShot` / `PopWallFinishCameraShot`，在 `OnMoverPostFinalize` 进入/退出 `WallFinish` 时本地即时推入/回收特写（含 `OnLeaveScene` 与 `EndPlay` 兜底回收）。 |
| `UGameplayAbility_PairedMovement` | 扩展 | 1. 新增蓝图可配属性（零硬编码路径）：`LeftWallFinishSceneAsset`、`RightWallFinishSceneAsset`、`bUseWallFinishSceneDuration`、`WallFinishCameraShotTag`、`WallFinishCameraShotPriority`、`bApplyWallFinishCameraToFollower`；<br>2. 启动会话时自动从终结 CAS 解析有效时长写入 `MotionParams.WallParams.WallFinishDurationSeconds`，并按 `MaxDuration + WallFinishDuration` 调整看门狗计时器；<br>3. `OnInputReleased` 在贴墙 `Active` 态调用 `RequestWallFinishOrGracefulStop` 调度 `bEnterWallFinish`（已在 `WallFinish` 时忽略重复松键）；`OnActiveLeaderMoverPostFinalize` 同时监听 `(WallState, Phase)` 驱动权威热切终结 CAS。 |

---

## 4. 编辑器资产配置清单（经 Live Unreal MCP）

1. **新建 PairedMovement 专属镜头资产**（`/ShinjukuShowdown/Experiences/ExperienceDefinitions/PairedMovement/Camera/`）：
   - `CR_Shot_PairedMovement_WallFinish`：调用 `UCameraAssetAuthoringLibrary::ConfigureDirectedShotRig` 配置漫画构图参数并编译。
   - `DA_CameraCatalog_PairedMovement`：复制自 `DA_CameraCatalog_Default`，注册 `Camera.Shot.ShinjukuShowdown.PairedMovement.WallFinish -> CR_Shot_PairedMovement_WallFinish`（`Main` 层、优先级 `110`、`ForceThirdPerson`）。
   - `CA_HeroCamera_PairedMovement`：调用 `UCameraAssetAuthoringLibrary::ConfigureHeroCameraAsset` 绑定 1P/3P/Spectator 基础 Rig 与 `DA_CameraCatalog_PairedMovement` 并编译。
2. **更新 [B_Pawn_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/PairedMovement/B_Pawn_PairedMovement.uasset)**：
   - `CameraStateComponent::CameraCatalog = DA_CameraCatalog_PairedMovement`
   - `GameplayCamera::CameraReference::CameraAsset = CA_HeroCamera_PairedMovement`
3. **更新 [GA_PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/PairedMovement/GA_PairedMovement.uasset)**：
   - `LeftWallSceneAsset = CAS_WallDrag_DragLoop_Left`
   - `RightWallSceneAsset = CAS_WallDrag_DragLoop_Right`
   - `LeftWallFinishSceneAsset = CAS_WallDrag_DragEnd_Left`
   - `RightWallFinishSceneAsset = CAS_WallDrag_DragEnd_Right`
   - `WallFinishCameraShotTag = Camera.Shot.ShinjukuShowdown.PairedMovement.WallFinish`
   - `bApplyWallFinishCameraToFollower = true`、`bUseWallFinishSceneDuration = true`
   - `MotionParams.WallParams.bEnableWallFinish = true`
4. 保存全部资产并回读验证引用与编译状态。

---

## 5. TDD 与验证清单

在 [PairedMovementTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/PairedMovementTest.cpp) 中先补齐测试再实现：

1. **状态晋升与控制效果测试**：验证 `FPairedMovementControlEffect(bEnterWallFinish)` 在贴墙 `Active` 态进入 `WallFinish`、冻结末态、清零当前速度、延长 `ExpirationServerFrame`；非贴墙时退化为 `bEndSession`；重复触发幂等；`NetSerialize` / `ShouldReconcile` 覆盖 `Phase` 与 `WallFinishStartServerFrame`。
2. **悬停锚点与延迟甩飞测试**：验证 `ComputeFollowerAnchor(..., bLeaderStationary = true)` 在 Leader 零速时零外推漂移；验证 `WallFinish` 结束后按冻结的贴墙前末速度/方向/墙法线正确计算 B 的甩出速度并路由 `Falling`。
3. **CAS 阶段解析与特写镜头构图测试**：验证 `(WallState, Phase)` 对 `DragStart` / `DragLoop_L/R` / `DragEnd_L/R` 的完整解析与缺失回退；验证 `UDirectedShotCameraNode::ComputeDirectedPose` 在 `LeftWall (Scalar=-1)` 与 `RightWall (Scalar=+1)` 下的机位开放侧放置与漫画 Dutch Roll 符号（`-12°` / `+12°`）；验证 `UPairedSceneActorComponent` 推入/回收 `WallFinish` 镜头句柄无残留。
4. **编译与资产回读**：使用 `Build.bat YanGameEditor Win64 Development` 校验编译，运行 `YanGame.ShinjukuShowdown.PairedMovement` 全部自动化测试通过，经 Unreal MCP 完成资产创建与回读验证；最终 PIE 联机实测交付用户。
