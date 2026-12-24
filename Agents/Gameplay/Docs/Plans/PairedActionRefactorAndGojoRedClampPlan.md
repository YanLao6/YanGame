# 通用双人交互底座（CAS + ChaosMover + GameplayCamera）重构与 GojoRedClamp 技能方案

## 1. 目标与已确认需求

1. **基础架构重构（零破坏兼容）**：将现有 [PairedMovement](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/GameplayAbility_PairedMovement.h) 中耦合的“通用双人 CAS + ChaosMover + GameplayCamera 编排底座”与“推墙拖拽”业务解耦分层，并按职责拆分近 2000 行的单文件实现，使后续同类技能可复用底座并仅扩展少量差异策略；保持既有 `Experience_PairedMovement` / `GA_PairedMovement` / `PairedMovementTest` 100% 兼容。
2. **新技能 `GojoRedClamp`（基于 `UGameplayAbility_PairedImpact`）**：
   - 使用 [CAS_GojoRedClamp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Content/Experiences/ExperienceDefinitions/GojoRed/CAS/CAS_GojoRedClamp.uasset)（已通过 Live Unreal MCP 核查：`Primary = Attacker`、`Secondary = Victim`，时长 `1.0s`，`FullBody` 槽位，含 `DisableLegIK = 1.0` 曲线，相对偏移 `Victim = (+58, 0, 0), Yaw = 180°`）。
   - **播放期间**：玩家 A（Leader）原地无位移、无重力悬停锁位（含空中释放不掉落），转向对齐自身水平前向；玩家 B（Follower）通过 `PairedFollow` 对齐贴合 CAS 相对位姿，禁用双方胶囊互撞、保留世界碰撞。
   - **特写镜头**：CAS 起播瞬间 A、B 双方同步切入同一导演特写机位（强制 `ForceThirdPerson`，参考漫画五条悟夹住宿傩贴脸指赫过肩构图），播完同帧恢复各自原 1P/3P 视角。
   - **播完击飞**：CAS 播完（`1.0s`）的确定性同步物理帧上，A 原地不动（`LeaderExitVelocityScale = 0`），B 沿 A 水平前向叠加可配击飞初速度与抬升直接进入 `Falling` 飞出；预留可选 `OnFinishTargetGameplayEffect` 与 `OnFinishGameplayCueTag` 槽位供后续挂载伤害/赫无重力/特效。
3. **独立测试 Experience**：新建 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoRedClamp/` 独立目录，全量资产经 Live `unreal-mcp-proxy` 创建、保存并回读验证。

---

## 2. 分层架构与文件拆分

```mermaid
flowchart TB
    subgraph CoreBase["通用双人交互底座 (ShinjukuShowdownRuntime/PairedMovement)"]
        Types["PairedMovementTypes<br/>FPairedCameraShotConfig / FPairedSceneSessionConfig<br/>FPairedMovementSyncState (bLeaderStationary) / ControlEffect / Math"]
        Sim["PairedMovementSimulation<br/>UPairedMovementInnerBackend & UPairedMovementSimulation<br/>64 帧 Leader 快照 + 同会话及退场宽限防互撞"]
        Modes["PairedMovementModes / PairedMovementTransitions<br/>UChaosPairedHoldMode (新增) + UChaosPairedFollowMode<br/>+ Ground / Air / Wall 模式与 6 个独立转换器"]
        SceneComp["UPairedSceneActorComponent<br/>通用阶段化 CAS + 导演特写驱动 (Active / WallFinish)"]
        AbilityBase["UGameplayAbility_PairedActionBase (新增抽象基类)<br/>帧对齐选人 / 同步调度 / 生命周期监控 / 完成 GE & Cue 钩子"]
    end

    subgraph Skills["具体技能层 (零重复代码)"]
        PushSkill["UGameplayAbility_PairedMovement<br/>推人 + 贴墙 + 贴墙终结 (保留原蓝图兼容)"]
        ImpactSkill["UGameplayAbility_PairedImpact (新增)<br/>原地锁位 CAS + 全程特写 + 播完定点击飞对方"]
    end

    AbilityBase --> PushSkill
    AbilityBase --> ImpactSkill
    AbilityBase --> SceneComp
    AbilityBase --> Types
    SceneComp --> Types
    Modes --> Sim
    Modes --> Types
```

文件职责与拆分：

| 文件 | 变动 | 职责 |
|---|---|---|
| [PairedMovementTypes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementTypes.h) / `.cpp` | 升级 | 新增 `FPairedCameraShotConfig`、`FPairedSceneSessionConfig` 与 `GojoRedClamp` 原生 Tag；扩展 `FPairedFollowerLaunchParams`（`bInheritPriorSpeed`）及 `FPairedMovementSyncState` / `FPairedMovementControlEffect`（`bLeaderStationary`）。 |
| [PairedMovementSimulation.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementSimulation.h) / `.cpp` | 升级 | `FLeaderFrameSnapshot` 增加 `bStationary` 标志并接入 `TryGetLeaderState_PhysicsThread`，确保 `PairedFollow` 在任意原地锁位技能下均零外推漂移。 |
| [PairedMovementModes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedMovementModes.h) / `.cpp` + `PairedMovementTransitions.cpp`（新增） | 升级 + 拆分 | 新增 `UChaosPairedHoldMode`（模式名 `PairedHold`）；将原 1921 行的 `.cpp` 按“模式”与“转换器”拆为两个聚焦实现文件；升级 `UChaosPairedFollowMode` 读取 `bStationary`。 |
| [PairedSceneActorComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/PairedSceneActorComponent.h) / `.cpp` | 重构升级 | 以单一 `FPairedSceneSessionConfig` 替代 10 个零散复制字段与长参数列表；将 `SyncWallFinishCameraShot` 泛化为 `SyncPairedCameraShot`（统一驱动 `Active` 与 `WallFinish` 特写镜头及 `bHoldEndPoseUntilMoverExit` 尾帧防闪回）；保留旧接口兼容重载或收敛调用。 |
| `Public/PairedMovement/GameplayAbility_PairedActionBase.h` + `Private/PairedMovement/GameplayAbility_PairedActionBase.cpp`（新增） | 新增基类 | 抽出通用双人交互技能底座（见第 3 节）。 |
| [GameplayAbility_PairedMovement.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/PairedMovement/GameplayAbility_PairedMovement.h) / `.cpp` | 重构精简 | 继承 `UGameplayAbility_PairedActionBase`，仅保留推人/贴墙/贴墙终结差异逻辑与全部既有 `UPROPERTY` 兼容字段。 |
| `Public/PairedMovement/GameplayAbility_PairedImpact.h` + `Private/PairedMovement/GameplayAbility_PairedImpact.cpp`（新增） | 新增技能类 | 继承 `UGameplayAbility_PairedActionBase`，配置原地锁位（`PairedHold` + `PairedFollow`）、单次 CAS 自动取时长、全程导演特写与播完定点击飞 B（A 不动）。 |

---

## 3. 核心类与结构体职责定义

### 3.1 数据契约与 Tag（`PairedMovementTypes`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `PairedMovementTags` | Native Tags | 新增 `Ability_ShinjukuShowdown_GojoRedClamp`、`InputTag_ShinjukuShowdown_GojoRedClamp`、`Camera_Shot_ShinjukuShowdown_GojoRedClamp_Closeup`。 |
| `FPairedCameraShotConfig` | `USTRUCT(BlueprintType)` | 可复用的导演特写镜头配置：`ShotTag`、`PriorityOverride = 110`、`bApplyToFollower = true`、`ScalarParam = 0.0f`、`bUseWallSideAsScalar = false`；提供 `IsValid()` 判定。 |
| `FPairedSceneSessionConfig` | `USTRUCT(BlueprintType)` | 单一聚合会话演出配置（随组件复制，替代零散字段）：`BaseSceneAsset`、`bLoopBaseScene`、`bHoldEndPoseUntilMoverExit`、`ActiveCameraShot`、`LeftWallSceneAsset`、`RightWallSceneAsset`、`LeftWallFinishSceneAsset`、`RightWallFinishSceneAsset`、`WallFinishCameraShot`。 |
| `FPairedFollowerLaunchParams` | 扩展既有 `USTRUCT` | 新增 `bInheritPriorSpeed = true`（推墙技能默认继承推进末速；原地定点击飞设为 `false`，严格输出 `ExtraLaunchSpeed` + `LaunchUpwardBoost` 而不混入追踪收敛残留速度）。 |
| `FPairedMovementSyncState` / `FPairedMovementControlEffect` | 扩展既有 `USTRUCT` | 新增 `bLeaderStationary = false`（接入 `NetSerialize` / `ShouldReconcile` / `Clear`）：`Start` 时清零主导方瞬时速度并置 `CurrentSpeed = 0`、`InitialAnchorVelocity = 0`，避免原地技能残留移动速度。 |

### 3.2 物理模式与仿真（`PairedMovementModes` / `PairedMovementSimulation`）

| 符号 | 基类 | 职责 |
|---|---|---|
| `UChaosPairedHoldMode` | `UChaosFlyingMode` | 通用原地无重力锁位模式（`ModeName = "PairedHold"`）：移除 `Mover_IsInAir`/`Mover_IsFlying` 防止 ABP 误进 `Falling`；`GenerateMove` 输出零线速度、按 `MaxTurnRateDegPerSec` 将 Yaw 平滑转至 `TravelDirection` 并刷新脚下地面黑板；`SimulationTick` 冻结 `TravelDirection` 与 `CurrentSpeed = 0`；仅挂 `UChaosPairedMovementExitCheck`（退出时按脚下地面自动回落 `Walking` 或 `Falling`）。 |
| `UChaosPairedFollowMode` | 既有扩展 | 透传 Leader 快照的 `bStationary` 与 `SyncState.bLeaderStationary` 至 `ComputeFollowerAnchor(..., bLeaderStationary)`，在原地技能中精确锁位无前向外推。 |

### 3.3 CAS + Camera 统一驱动组件（`UPairedSceneActorComponent`）

- 维护单一 `FPairedSceneSessionConfig`（本地 `ActiveSessionConfig` + 复制 `ReplicatedSessionConfig`），预加载所有涉及的 CAS 软动画路径。
- `ResolveDesiredCameraShot(PairedState, OutConfig, OutEffectiveScalar)`：按当前 `(Phase, WallState)` 统一解析目标特写镜头（`WallFinish` 优先 `WallFinishCameraShot` 并用墙侧符号作为 `ScalarParam`；`Active` 使用 `ActiveCameraShot`）。
- `SyncPairedCameraShot(...)` / `PopPairedCameraShot()`：替代原 WallFinish 专用镜头函数；在 `ConfigureActiveMontageForPairedMovement`（起播首帧）与 `OnMoverPostFinalize`（运行期）自动同步推入/切换/回收 `bLocalOnly = true` 的 `Main` 层特写，并在 `OnLeaveScene` / `UninitializeComponent` / `EndPlay` 对称回收，彻底杜绝镜头滞留。
- 当 `bHoldEndPoseUntilMoverExit` 为真且非循环时，关闭 `MontageInstance->bEnableAutoBlendOut` 并在 `CanLeaveScene` 拦截蒙太奇提前退场，直至 `ExpirationServerFrame` 同步击飞瞬间以 `0.05s` 短混出离开。

### 3.4 通用技能基类与定点击飞技能

| 符号 | 基类 | 职责 |
|---|---|---|
| `UGameplayAbility_PairedActionBase` | `UYanGameplayAbility` | 抽象基类，完整拥有选人帧同步（`FPairedMovementActivationTargetData`）、`TargetingPreset` 串号防竞态、参与方有效性/互斥检查、自动推导 CAS 偏移与有效时长、双端同帧控制效果下发与回滚、`UPairedSceneActorComponent` 启动/退出、死亡/`EndPlay`/看门狗收尾，以及可选 `OnFinishTargetGameplayEffect` / `OnFinishGameplayCueTag` 完结扩展钩子；向子类暴露 `BuildSessionMotionParams`、`BuildSceneSessionConfig`、`ShouldStartWithStationaryLeader`、`OnPairedInputReleased`、`OnPairedLeaderMoverFinalized`、`OnPairedSessionCompleted` 虚函数。 |
| `UGameplayAbility_PairedMovement` | `UGameplayAbility_PairedActionBase` | 覆写上述钩子承接推人/贴墙/贴墙终结业务，保留全部既有 `UPROPERTY` 名称与公开方法，零破坏兼容 `GA_PairedMovement`。 |
| `UGameplayAbility_PairedImpact` | `UGameplayAbility_PairedActionBase` | 通用原地 CAS 演出 + 特写 + 播完定点击飞技能：默认 `LeaderGroundModeName = LeaderAirModeName = "PairedHold"`、`FollowerModeName = "PairedFollow"`、`bLoopSceneAnimation = false`、`bHoldEndPoseUntilMoverExit = true`、`bEndOnInputRelease = false`、`bUseSceneDuration = true`、`LeaderExitVelocityScale = 0`；提供蓝图可配 `KnockbackSpeed`（默认 `2400 cm/s`）、`KnockbackUpwardBoost`（默认 `380 cm/s`）、`MaxKnockbackSpeed`（默认 `3500 cm/s`）、`LeaderTurnRateDegPerSec`（默认 `1440 deg/s`）、`FallbackDurationSeconds`（默认 `1.0s`）及 `ActiveCameraShot`。 |

---

## 4. `GojoRedClamp` 特写镜头构图参数（基于实测骨骼坐标）

根据 Live Unreal MCP 实测 `AS_GojoRedClamp_Attacker` / `AS_GojoRedClamp_Victim` 在 Attacker 胶囊空间（`+X` 前、`+Y` 右、`+Z` 上）的关键骨骼位置：
- Attacker（五条悟）：`head = (-9.7, +10.7, +54.5)`、`hand_r`（指赫右手）`= (+11.5, +2.0, +60.5)`、`hand_l = (-2.2, -55.4, +46.1)`
- Victim（宿傩，相对偏移 `(+58, 0, 0), Yaw = 180°`）：`head = (+43.4, +1.0, +57.8)`、`pelvis = (+63.7, 0.0, -5.8)`

将 `UDirectedShotCameraNode` 置于 Victim 右肩后外侧（`Actor Y < 0`）略高处回望 Attacker，可精确复现漫画构图（前景左侧为宿傩右肩与侧头，中央为五条悟抬手贴脸指赫，右上为五条悟仰头侧脸，远右边缘为五条悟张开的左手）：

- `AnchorActor = Leader (Attacker)`、`FocusTarget = Follower (Victim)`
- `LocalCameraOffset = (135.0, -110.0, 82.0)`
- `LookAtOffset = (-4.0, -6.0, 36.0)`、`TargetBlendAlpha = 0.42`
- `DutchRollDegrees = -10.0°`、`bMirrorLateralByShotScalar = false`
- `FieldOfView = 52.0°`、`CollisionProbeRadius = 12.0`、`SafeAnchorOffset = (25.0, 0.0, 55.0)`
- `EnterBlendTime = 0.08s`、`ExitBlendTime = 0.18s`、`ForcedPerspective = ForceThirdPerson`

---

## 5. 独立测试 Experience 资产清单（经 Live Unreal MCP）

根目录：`/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoRedClamp/`（已验证位于 `ShinjukuShowdown.uasset` 递归扫描路径下，零 `YanGameCore` 反向依赖）：

1. **Camera 资产**（`GojoRedClamp/Camera/`）：
   - `CR_Shot_GojoRedClamp_Closeup`（`ConfigureDirectedShotRig` + 编译）
   - `DA_CameraCatalog_GojoRedClamp`（复制自 `DA_CameraCatalog_PairedMovement`，注册 `Camera.Shot.ShinjukuShowdown.GojoRedClamp.Closeup`）
   - `CA_HeroCamera_GojoRedClamp`（`ConfigureHeroCameraAsset` + 编译）
2. **核心玩法资产**：
   - `MoverSet_GojoRedClamp`：注册 `PairedHold`（`UChaosPairedHoldMode`）、`PairedFollow`（`UChaosPairedFollowMode`）与全局 `UChaosPairedMovementEnterCheck`
   - `B_Pawn_GojoRedClamp`：复制自 `B_Pawn_PairedMovement`，绑定 `DA_CameraCatalog_GojoRedClamp` 与 `CA_HeroCamera_GojoRedClamp`
   - `DA_TargetingPreset_GojoRedClamp`：球体选人 + `UPairedMovementTargetingFilter` + 距离排序
   - `IA_GojoRedClamp`、`IMC_GojoRedClamp`（默认 `F` 键）、`InputConfig_GojoRedClamp`（映射 `InputTag.ShinjukuShowdown.GojoRedClamp`）
   - `GA_GojoRedClamp`（父类 `UGameplayAbility_PairedImpact`）：配置 `SceneAsset = CAS_GojoRedClamp`、`TargetingPreset = DA_TargetingPreset_GojoRedClamp`、`ActiveCameraShot.ShotTag = Camera.Shot.ShinjukuShowdown.GojoRedClamp.Closeup`、`KnockbackSpeed = 2400`、`KnockbackUpwardBoost = 380`
   - `AbilitySet_GojoRedClamp`：授予 `GA_GojoRedClamp` 并绑定输入 Tag
   - `PawnData_GojoRedClamp`：绑定 `B_Pawn_GojoRedClamp`、输入/技能配置与 `MoverSet_GojoRedClamp` + 基础 `MoverSet_Test`
   - `Experience_GojoRedClamp`：引用 `PawnData_GojoRedClamp`、`ActionSet_Core`、`ActionSet_CoreHUD` 与能力/输入注入 Action
3. 保存全部资产、逐项回读验证引用及 `AssetToolset.ValidateAssets`。

---

## 6. TDD 与验证清单

在 [PairedMovementTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/PairedMovementTest.cpp) 中先补齐测试再实现（并保留原有全部用例不回归）：

1. **原地锁位与精准击飞物理测试**：验证 `bLeaderStationary` 下 `ControlEffect(START)` 清零速度与 `CurrentSpeed = 0`；验证 `UChaosPairedHoldMode` 零位移输出与转向收敛；验证 `bInheritPriorSpeed = false` 时退出击飞严格按 `Forward * KnockbackSpeed + Up * KnockbackUpwardBoost` 输出、且 `LeaderExitVelocityScale = 0` 下 A 速度归零不移动；验证 `NetSerialize` / `ShouldReconcile` 覆盖新增字段。
2. **通用阶段特写与 `CAS_GojoRedClamp` 构图测试**：验证 `FPairedSceneSessionConfig` 在 `Active` 与 `WallFinish` 阶段均能对称推入/回收双方镜头句柄且无残留；验证 `UDirectedShotCameraNode::ComputeDirectedPose` 按实测骨骼坐标生成左侧前景 Victim、中央指赫 `hand_r`、右侧 Attacker `head` 的构图投影；验证 `UGameplayAbility_PairedImpact` 自动推导 `CAS_GojoRedClamp` 相对偏移 `(+58, 0, 0), Yaw = 180°` 与 `1.0s` 时长。
3. **编译、单测与资产验证**：通过 `Build.bat YanGameEditor Win64 Development`（或编辑器 Live Coding 视编辑器状态）校验编译；运行 `YanGame.ShinjukuShowdown.PairedMovement` 全部自动化测试通过；通过 Live Unreal MCP 完成 `GojoRedClamp` 资产创建、校验与回读；PIE 实测交付用户。
