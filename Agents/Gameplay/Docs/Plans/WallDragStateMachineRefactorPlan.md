# WallDrag 状态机重构、CAS 演出与镜像适配方案

> 本文档为重构实施前的完整设计方案（仅规划，待确认后再进入编码与资产修改）。

## 1. 分镜对照与已确认演出规则

### 1.1 分镜节拍拆解

| 分镜图 | 对应阶段 | 画面与物理含义 | 动画资产 | 特写镜头 |
|---|---|---|---|---|
| ![分镜1：摁在墙上摩擦](./Assets/WallDrag/storyboard_1_walldrag_loop.jpg) | **分镜 1：贴墙摩擦（主方向）**<br>`GA_WallDrag_WallDrag` | 攻方将守方摁在墙上沿墙高速摩擦推进，墙体沿路断裂飞溅 | `CAS_WallDrag_DragLoop`（对应侧镜像版本，外源轨迹循环） | **不做特写**（保持常规会话视角：攻方偏好视角，守方强制 3P 防眩晕） |
| ![分镜4：反方向贴墙摩擦镜像](./Assets/WallDrag/storyboard_4_walldrag_loop_mirror.jpg) | **分镜 4：贴墙摩擦（反方向镜像）**<br>`GA_WallDrag_WallDrag` | 墙体位于攻方另一侧时的对称贴墙摩擦动作 | 根据摩擦方向与墙法线自动切换的**另一侧镜像版** `CAS_WallDrag_DragLoop` | **不做特写**（同分镜 1） |
| ![分镜2：摁在墙上的最后一瞬间特写](./Assets/WallDrag/storyboard_2_fling_windup_closeup.jpg) | **分镜 2：摁在墙上的最后一瞬间**<br>`GA_WallDrag_Fling`（Sub-phase A：贴墙终结蓄力） | 贴墙摩擦末端、守方尚未进入 Falling 的最后一瞬；`ContextualScene` 锁位防掉落，攻方发力蓄势准备甩出 | 左右镜像版 `CAS_WallDrag_DragEnd`（**有效播完时长缩短至 0.5 秒**；**仅贴墙摩擦结束后播放**） | **特写镜头 1**：与 `CAS_WallDrag_DragEnd` **同时开启**（攻守同步 `PushCameraShot`，`FlingWindupCameraShotTag` + 侧向符号 `WallSide` 防穿墙），播完即结束 |
| ![分镜3：对方刚被抛出去的第一个瞬间特写](./Assets/WallDrag/storyboard_3_fling_release_closeup.jpg) | **分镜 3：对方刚被抛出去的第一个瞬间**<br>`GA_WallDrag_Fling`（Sub-phase B：脱手甩出瞬间） | `CAS_WallDrag_DragEnd` 播完瞬间，**立刻解除守方控制并执行物理击飞将对方抛出去**，攻方处于挥臂脱手收势的第一瞬间 | 预留左右镜像**脱手收势动画槽位**（`LeftWallReleaseAnimMontage` / `RightWallReleaseAnimMontage`），**当前动画未制作，先留空** | **特写镜头 2**：在物理击飞瞬间紧接特写 1 切入（`FlingReleaseCameraShotTag` + 可配置时长 `FlingReleaseCloseupDurationSeconds`），捕捉“刚被抛出去”的第一瞬间后回收并收尾 |

### 1.2 全流程状态表

| 阶段 | 状态 Ability（蓝图） | 移动与物理机制 | CAS / 动画策略 | 镜头策略 | 退出与流转条件 |
|---|---|---|---|---|---|
| **0. 起手选人** | `GA_WallDrag_Start`<br>(`UGameplayAbility_WallDrag`) | `LocalPredicted`；客户端上报物理帧戳，服务端对齐物理帧后运行 90°/5m `UTargetingPreset` | 无（命中即同帧无缝进入 `Carry`） | 保持 | 命中 → `CommitAbility` + 初始化 `UInteractionSessionComponent` → 转 `Carry`；未命中 → 结束且不进冷却 |
| **1. 抓持飞行** | `GA_WallDrag_Carry`<br>(`UGameplayAbility_WallDragCarry`) | 攻方 `WallDragCarry`（类下落空控）；守方 `WallDragCarried`（被动追踪锚点）；禁用配对胶囊互撞 | `CAS_WallDrag_DragStart`（`ExternalTrajectory` 循环，由 `WallDragCarry` 会话门控，直到撞墙或 Carry 结束） | 攻方保持偏好视角，守方强制 3P 防眩晕（跨阶段持久化） | • 撞墙 → `WallDrag`<br>• 撞地且 `GroundDrag` → `GroundDrag`<br>• **松开技能键（F）** / 超时 / 撞天花板 → 直接转 `Fling`（空中直甩） |
| **2. 贴墙摩擦** | `GA_WallDrag_WallDrag`<br>(`UGameplayAbility_WallDragSurfaceDrag`) | `WallGrindAuthorityComponent` 3D 表面折线推进 + 步进伤害/Load + Chaos 局部定向断裂 + 材质 Cue/震屏 | **分镜 1 & 分镜 4**：按 $s = \mathbf{N} \cdot (\mathbf{U} \times \mathbf{T})$ 判定左/右墙，在 `LeftWallDragLoopSceneAsset` / `RightWallDragLoopSceneAsset` 间自动切换镜像 `CAS_WallDrag_DragLoop` | **不做特写**，延续会话视角覆写 + 步进震屏 | • **松开技能键（F）** → `StopActivePair(ReleasedByAttacker)` 产出实时末端快照 → 转 `Fling`<br>• 路径终点/减速归零/时长上限 → 转 `Fling`<br>• 斜墙碰地且允许转地 → 转 `GroundDrag` |
| **3. 贴地摩擦** | `GA_WallDrag_GroundDrag`<br>(`UGameplayAbility_WallDragSurfaceDrag`) | 贴地 3D 折线推进 + 侧后编队（避免叠罗汉）+ 步进伤害/破坏 | 地面循环 CAS（可选，留空按开关回退默认摩擦循环） | **不做特写**，延续会话视角覆写 + 步进震屏 | • **松开技能键（F）** / 自然结束 → 转 `Fling` |
| **4. 终结甩飞** | `GA_WallDrag_Fling`<br>(`UGameplayAbility_WallDragFling`) | • **贴墙摩擦末端**：先以 `ContextualScene` 锁位防掉落并做墙角外推防穿透校验；播完瞬间解除抓取/眩晕并执行真实物理击飞（`ApplyNoLanding` + 击飞 GE + 终结伤害 + 免疫 + 延迟恢复配对碰撞）<br>• **空飞松键/超时/天花板/空间受阻**：跳过特写与 CAS，直接纯物理直甩 | • **Sub-phase A（分镜 2）**：左右镜像 **0.5s** `CAS_WallDrag_DragEnd`（仅贴墙摩擦触发）<br>• **Sub-phase B（分镜 3）**：预留左右镜像脱手收势 Montage 槽位（**当前先留空**） | • **分镜 2**：播 `CAS_WallDrag_DragEnd` 时同步推入**特写镜头 1**（`FlingWindupCameraShotTag`）<br>• **分镜 3**：物理击飞瞬间切换**特写镜头 2**（`FlingReleaseCameraShotTag` + 可配置时长），结束后回收 | 释放短特写 / 收势结束（若分镜 3 特写与动画均留空则击飞同帧立即结束）→ `FinishSession` |
| **任意阶段异常** | `UInteractionSessionComponent` | 监听 BreakFree / 死亡 / `EndPlay` / 攻方被第三方打断 | 立即 `ForceLeaveActiveScene` 与停止收势动画 | 立刻回收视角覆写与全部特写运镜 | `AbortSession` 幂等清理全部状态、标签、碰撞忽略与 Mover 效果 |

---

## 2. 总体状态流转与分层架构

```mermaid
flowchart TB
    subgraph Core["YanGameplay 通用交互状态机底座 (可复用于所有双人交互技能)"]
        Session["UInteractionSessionComponent (Replicated)<br/>共享会话生命周期 / 共享控制GE / 视角覆写 / 同步特写运镜 / 跨状态松键同步 / 安全打断兜底"]
        StateBase["UAbilityStateBase : UYanGameplayAbility<br/>单阶段状态节点基类：Transitions[] + 本阶段GE + 无空窗 TransitionToState / FinishSession"]
        TransBase["UAbilityStateTransition (EditInlineNew)<br/>轻量转换器基类 + 通用 Timeout / InputRelease"]
    end

    subgraph Mover["YanGameMover 移动协同层"]
        CarryMode["UChaosWallDragCarryMode / CarriedMode<br/>主从抓持飞行 + 配对胶囊免互撞"]
        GrindAuth["UWallGrindAuthorityComponent<br/>新增 ReleasedByAttacker 实时末端快照"]
    end

    subgraph Skill["ShinjukuShowdownRuntime 具体状态节点与双侧镜像 CAS"]
        S0["GA_WallDrag_Start (UGameplayAbility_WallDrag)<br/>本地预测 + 物理帧对齐 + 90°/5m Targeting → 启动 Session"]
        S1["GA_WallDrag_Carry (UGameplayAbility_WallDragCarry)<br/>CarryMode + CAS_WallDrag_DragStart 循环"]
        S2["GA_WallDrag_WallDrag (UGameplayAbility_WallDragSurfaceDrag)<br/>分镜1 & 4：WallGrind + 左右墙镜像 CAS_WallDrag_DragLoop (无特写)"]
        S3["GA_WallDrag_GroundDrag (UGameplayAbility_WallDragSurfaceDrag)<br/>贴地 3D 摩擦 + 侧后编队 (无特写)"]
        S4["GA_WallDrag_Fling (UGameplayAbility_WallDragFling)<br/>分镜2：贴墙 0.5s 镜像 CAS_WallDrag_DragEnd + 特写1<br/>分镜3：播完即物理击飞 + 留空收势动画槽位 + 特写2<br/>空飞/天花板/受阻：纯物理直甩"]
    end

    S0 -->|"Targeting 命中"| S1
    S1 -->|"SurfaceHit (墙面, 判定 LeftWall / RightWall)"| S2
    S1 -->|"SurfaceHit (地面 & GroundDrag)"| S3
    S1 -->|"InputRelease (松键) / Timeout / 天花板直甩"| S4
    S2 -->|"GrindEnd (墙底碰地转地)"| S3
    S2 -->|"InputRelease (松键) / GrindEnd (自然结束)"| S4
    S3 -->|"InputRelease (松键) / GrindEnd (自然结束)"| S4
    Session -.->|"任意时刻 Break / 死亡 / 第三方打断 / EndPlay"| Abort["AbortSession 幂等清理"]
```

---

## 3. 核心类、结构体与镜像判别设计

> 遵循项目编码规范：新建通用类不加 `Yan` 前缀；精简实体数量；C++ 零硬编码资产路径。

### 3.1 `YanGameplay` 通用状态机底座
路径：`Plugins/YanGameCore/Source/YanGameplay/Public/Abilities/StateMachine/` 与 `Private/Abilities/StateMachine/`

| 符号 | 基类 / 类型 | 职责 |
|---|---|---|
| `FAbilityStateTransitionPayload` | `USTRUCT` | 状态切换携带的强类型上下文：`TargetActor`、`ReasonTag`、`FInstancedStruct ExtraData`（让底座与 WallDrag 业务结构体完全解耦）。 |
| `FAbilityStateTransitionResult` | `USTRUCT` | 转换评估输出：`bShouldTransition`、`NextStateTag`、`Payload`。 |
| `UAbilityStateTransition` | `UObject`（Abstract, EditInlineNew, DefaultToInstanced） | 参考 `UBaseMovementModeTransition`，内联配置于状态蓝图 `Transitions[]`；提供 `OnStateEnter`、`OnStateExit`、`Evaluate(DeltaTime)` 与事件触发入口 `RequestTransition`。 |
| `UAbilityTransition_Timeout` | `UAbilityStateTransition` | 通用阶段超时转换器（`DurationSeconds` + `NextStateTag`）。 |
| `UAbilityTransition_InputRelease` | `UAbilityStateTransition` | 通用松键转换器：订阅 `UInteractionSessionComponent::OnSessionInputReleased`；若进入本状态前已松键，支持首帧立即流转。 |
| `UInteractionSessionComponent` | `UActorComponent`（Replicated, BlueprintSpawnableComponent） | 挂载在攻方 Pawn（`B_Pawn_WallDrag` 预挂载，测试环境兼容 `FindOrCreate`），跨多阶段 State Ability 持久维护共享资源，消除状态切换空窗期：<br>1. 共享会话上下文：`SessionId`（Replicated）、`Victim`（Replicated）、`ActiveStateTag`（Replicated）、`TrackedReleaseInputTag`（Replicated）；<br>2. 共享状态与安全兜底：统一管理 `Status.Grabbed` / `Stun` / 攻方活跃态 GE 与标签，监听双端 `OnEndPlay`、`OnDeathStarted` 及攻方被第三方打断标签，任一异常即触发 `AbortSession` 幂等清理；<br>3. 共享镜头与同步特写：维护会话视角覆写栈；提供 `PushSessionCameraShot(ShotTag, PriorityOverride, ScalarParam, bApplyToVictim)` 与 `PopSessionCameraShot()`，支持同会话内从特写 1 平滑替换为特写 2 并成对回收（互相设为 `FocusTarget`）；提供通用 `PlayCameraShakeOnParticipants` 与 `TriggerGameplayCue`；<br>4. 跨状态可靠松键同步：客户端通过 `UModularAbilitySystemComponent::IsInputTagActive(TrackedReleaseInputTag)` 零空窗监测松键（不受子 Ability 切换间隙影响），松开即发 Reliable Server RPC `ServerNotifyInputReleased(SessionId)` 通知服务端触发转换；<br>5. 状态切换协调与 Tick 驱动：管理 `PendingTransitionPayload`、当前 `ActiveState`、以及统一驱动 `ActiveState->TickState(DeltaTime)`。 |
| `UAbilityStateBase` | `UYanGameplayAbility`（Abstract, Blueprintable） | 单阶段状态能力基类：持有 `StateTag`、`Transitions[]` 与本阶段局部 GE；提供 `TransitionToState`（置 `bIsTransitioning = true` → 写 Payload → `SendGameplayEventToActor` 激活下一状态 → 结束自身且**不释放 Session 共享资源**）与 `FinishSession`（彻底收尾清理）；外部取消且非切换中时自动触发 `Session->AbortSession`。 |

### 3.2 `YanGameMover` 扩展
- 修改 [WallGrindAuthorityComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameMover/Public/MoverMode/WallGrind/WallGrindAuthorityComponent.h) & `.cpp`：
  - `EWallGrindEndReason` 新增 `ReleasedByAttacker`。
  - `EndPair(EWallGrindEndReason::ReleasedByAttacker)` 刷新当前仿真时刻的实时末端位姿快照 `FWallGrindEndSnapshot`（`EndLocation`、`EndTangent`、`EndSurfaceNormal`、`TotalTraveledDistance`）并正常广播 `OnPairEnded`。

### 3.3 `ShinjukuShowdownRuntime` 业务层与左右镜像 CAS 机制

1. **左右墙摩擦方向（`EWallDragWallSide`）数学判别**（位于新增 `WallDrag/States/WallDragStateTypes.h/.cpp`）：
   - 枚举：`enum class EWallDragWallSide : uint8 { LeftWall, RightWall }`。
   - 判别函数 `WallDragMath::ComputeWallSide(const FVector& Tangent, const FVector& SurfaceNormal)`：
     - 在 UE 左手坐标系下，前进方向右侧单位向量 $\mathbf{R}_{\text{move}} = (\mathbf{U} \times \mathbf{T}).\text{GetSafeNormal}()$；
     - 若 $\mathbf{N} \cdot \mathbf{R}_{\text{move}} \ge 0$（墙面外法线指向前进方向右侧 → 墙体在攻方左侧），返回 `LeftWall`（对应镜头侧向符号 `-1.0f`）；
     - 若 $\mathbf{N} \cdot \mathbf{R}_{\text{move}} < 0$（墙面外法线指向前进方向左侧 → 墙体在攻方右侧），返回 `RightWall`（对应镜头侧向符号 `+1.0f`）。
   - 该 `WallSide` 随 `FWallDragSurfaceTransitionData` 从 `Carry → WallDrag` 传入，并随 `FWallDragFlingTransitionData` 从 `WallDrag → Fling` 透传，保证**分镜 1/4（贴墙循环）、分镜 2（贴墙终结特写）、分镜 3（脱手抛出瞬间特写与收势槽位）的左右朝向全程一致**。

2. **扩展 [MoverContextualAnimSceneActorComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Throw/MoverContextualAnimSceneActorComponent.h) & `.cpp`**：
   - 新增 `EContextualSceneExternalTrajectorySource`（`WallGrind`、`WallDragCarry`）。
   - 扩展 `StartExternalTrajectoryContextualAnimScene` 与 `IsExternalTrajectoryActiveForSession`，使客户端在 `Carry` 阶段也能按 `FWallDragCarrySyncState::SessionId` / `Mover_IsWallDragCarrying` 确定性同步起播 `CAS_WallDrag_DragStart` 并循环维持，直至撞墙切入 `DragLoop` 或结束退出。

3. **扩展 [WallDragGameplayTags.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/WallDrag/WallDragGameplayTags.h) & `.cpp`**：
   - 新增子状态原生 Tag：
     - `Ability.ShinjukuShowdown.WallDrag.Carry`
     - `Ability.ShinjukuShowdown.WallDrag.WallDrag`
     - `Ability.ShinjukuShowdown.WallDrag.GroundDrag`
     - `Ability.ShinjukuShowdown.WallDrag.Fling`

4. **拆分后的状态类与专用转换器**：
   - `WallDrag/States/WallDragStateTypes.h/.cpp`：拆分后的各阶段配置结构体、`EWallDragWallSide`、状态切换载荷结构体（`FWallDragSurfaceTransitionData`、`FWallDragFlingTransitionData`）以及纯数学工具 `WallDragMath`。
   - `WallDrag/States/WallDragTransitions.h/.cpp`：
     - `UWallDragTransition_SurfaceHit`：Carry 阶段前探表面，采样 3D 表面折线、计算 `EWallDragWallSide`，裁决转 `WallDrag` / `GroundDrag` / `Fling`。
     - `UWallDragTransition_GrindEnd`：监听 `WallGrindAuthorityComponent::OnPairEnded`，分发 `AbortSession`（挣脱/异常）、斜墙碰地转 `GroundDrag`、或自然结束/松键转 `Fling`（透传末端切线、法线与 `WallSide`）。
   - [UGameplayAbility_WallDrag.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/WallDrag/UGameplayAbility_WallDrag.h) & `.cpp`（`Start` 入口状态）：预测起手 + 物理帧对齐 + 90°/5m 选人 + `CommitAbility` + 初始化 `UInteractionSessionComponent`（配置 `InputTag.ShinjukuShowdown.WallDrag` 松键追踪、共享 GE 与视角覆写）→ `TransitionToState(Carry)`。
   - `WallDrag/States/GameplayAbility_WallDragCarry.h/.cpp`（`Carry` 状态）：同步帧提交双人 Carry 移动与配对接触禁用；启动外源轨迹 `CAS_WallDrag_DragStart` 循环；刷新守方锚点；检测 BreakFree；挂载 `SurfaceHit`、`InputRelease`（松键立即中止飞行并直甩）、`Timeout` 转换器。
   - `WallDrag/States/GameplayAbility_WallDragSurfaceDrag.h/.cpp`（`WallDrag` / `GroundDrag` 共用基类，**对应分镜 1 & 分镜 4，不做特写**）：
     - 配置 `LeftWallDragLoopSceneAsset` 与 `RightWallDragLoopSceneAsset`（以及地面循环槽位与回退开关），按 `WallSide` 选取对应镜像 `DragLoop` CAS；支持左右墙各自微调 `YawOffsetFromTangent`；
     - 负责 `WallGrind` 启动、同帧衔接结束 `Carry`（保留配对胶囊禁用）、步进伤害、Chaos 局部定向断裂与材质 Cue/震屏；松键时调用 `StopActivePair(ReleasedByAttacker)` 产出实时末端快照转入 `Fling`。
   - `WallDrag/States/GameplayAbility_WallDragFling.h/.cpp`（`Fling` 状态，**拆分为分镜 2 + 分镜 3 两个连续节拍**）：
     - **配置槽位**：
       - 分镜 2（贴墙最后瞬间）：`LeftWallFlingSceneAsset`、`RightWallFlingSceneAsset`（指向左右镜像版 0.5s `CAS_WallDrag_DragEnd`，任一留空自动回退另一侧）、`FlingWindupCameraShotTag`（特写镜头 1）、`FlingWindupCameraShotPriority`；
       - 分镜 3（刚被抛出去第一瞬间）：`LeftWallReleaseAnimMontage`、`RightWallReleaseAnimMontage`（**脱手收势动画槽位，当前未制作先留空**）、`FlingReleaseCameraShotTag`（特写镜头 2，可与特写 1 相同或配置专属抛出瞬间机位）、`FlingReleaseCloseupDurationSeconds`（特写 2 持续时间，如 `0.25s`，留空或 `<= 0` 时同帧收尾）、`bApplyReleaseCloseupToVictim`（控制特写 2 是仅攻方还是双端同步）；
       - 通用甩飞结算参数：墙角外推防穿透、`FWallDragFlingMathConfig`、`FlingLaunchEffect`、`FlingDamageWallEffect`、`FlingDamageAirEffect`、`ImmunityEffect`、`FlingCueTag`、`FlingCameraShakeTag`、`NoLandingDurationSeconds`、`FlingPairContactClearDelaySeconds`、`AttackerFlingFollowThroughSpeed`。
     - **运行时序**：
       1. 若满足 `bFromSurfaceDrag && SurfaceType == ESurfaceDragType::Wall` 且墙角寻位无阻塞：
          - **进入分镜 2**：`ContextualScene` 锁位启动对应镜像 0.5s `CAS_WallDrag_DragEnd` **并同时推送特写镜头 1（`FlingWindupCameraShotTag`）**；
          - 监听 `OnLeftSceneDelegate`（加安全超时兜底）；
          - **CAS 播完离场瞬间进入分镜 3**：
            1. 立即回收特写镜头 1、移除守方 `Status.Grabbed`/Stun 控制效果，并**立刻执行物理击飞释放**（攻方保留有限水平惯性、守方 `ApplyNoLanding` + `FlingLaunchEffect` + `FlingDamageWallEffect` + `ImmunityEffect` + 延迟恢复配对碰撞 + Cue/震屏）；
            2. 若配置了分镜 3 的收势动画槽位（当前留空）则按 `WallSide` 播放对应收势 Montage；若配置了 `FlingReleaseCameraShotTag` 且 `FlingReleaseCloseupDurationSeconds > 0` 则紧接推送**特写镜头 2** 并启动短定时器；
            3. 待分镜 3 短特写定时器/收势动画结束（若均留空则立刻），回收特写镜头 2 并调用 `FinishSession(/*bWasAborted=*/false)`；
       2. 若非贴墙路径（Carry 松键 / Carry 超时 / 天花板 / 地面）或墙角空间受阻：跳过分镜 2/3 特写与 CAS，直接执行物理击飞释放并 `FinishSession`。

5. **直接删除旧代码**：
   - 删除 `WallDragSessionComponent.h/.cpp` 与 `WallDragConfigDataAsset.h/.cpp`。

---

## 4. C++ 与编辑器资产配置分工

- **C++ 层**：完成上述通用状态机框架、Mover `ReleasedByAttacker`、`WallDragCarry` 外源轨迹门控、`EWallDragWallSide` 左右镜像选取、4 个状态基类（含分镜 2 & 分镜 3 双特写与留空收势槽位）、专用转换器及单元测试。
- **编辑器资产层（经 Unreal MCP 执行）**：
  1. **缩短 `CAS_WallDrag_DragEnd` 至 0.5 秒**：为 `CAS_WallDrag_DragEnd` 复制独立的攻守 Montage（不修改 `CAS_WallDrag_DragLoop` 共用的受击方 Montage），设置 `RateScale` 使有效播完时长精确为 **0.5 秒**并回填至 `CAS_WallDrag_DragEnd`。
  2. **制作左右方向镜像 CAS 资产**：
     - 核查项目 `SK_Mannequin` 的 `UMirrorDataTable`（无现成时在编辑器生成并配置左右骨骼镜像表）；
     - 基于现有 `CAS_WallDrag_DragLoop`（对应分镜 1 & 4）与 0.5s 版 `CAS_WallDrag_DragEnd`（对应分镜 2），分别产出左右墙镜像 CAS 资产（`CAS_WallDrag_DragLoop_Left` / `CAS_WallDrag_DragLoop_Right`、`CAS_WallDrag_DragEnd_Left` / `CAS_WallDrag_DragEnd_Right`，并同步镜像 `meshToScene` 相对位姿与对应镜像 Montage）；
     - 将外源轨迹循环 CAS（`CAS_WallDrag_DragStart`、`CAS_WallDrag_DragLoop_Left/Right`）配置进 `DA_ContextualSceneModes_WallDrag` 为 `ExternalTrajectory`，终结 CAS（`CAS_WallDrag_DragEnd_Left/Right`）配置为 `RootMotion`。
  3. **更新 `B_Pawn_WallDrag`**：挂载 `UInteractionSessionComponent`（启用复制），保障联机客户端松键 RPC 通道畅通。
  4. **新建并迁移 5 个状态蓝图**：在 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/WallDrag/` 下创建 `GA_WallDrag_Start`、`GA_WallDrag_Carry`、`GA_WallDrag_WallDrag`、`GA_WallDrag_GroundDrag`、`GA_WallDrag_Fling`，迁入旧 `DA_WallDragConfig` 全部参数、GE、Cue、Shake、各阶段 CAS（含左右镜像槽位）及特写镜头配置（`GA_WallDrag_WallDrag` 无特写；`GA_WallDrag_Fling` 配置分镜 2 特写 1、分镜 3 特写 2 与留空的收势动画槽位），并配置各蓝图的 `AbilityTriggers` 与内联 `Transitions[]`。
  5. **更新 `AbilitySet_WallDrag` 并清理废弃资产**：授予 5 个新状态能力（仅 `GA_WallDrag_Start` 绑定 `InputTag.ShinjukuShowdown.WallDrag`），确认无残留引用后删除旧 `DA_WallDragConfig` 与旧 `GA_WallDrag`。

---

## 5. TDD 与验证计划

1. **C++ 自动化测试（先写测试再实现）**：
   - 更新 [WallDragGameplayTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/WallDragGameplayTest.cpp) 并覆盖：
     - `WallDragMath::ComputeWallSide`：左墙 / 右墙 / 倒斜墙左右镜像判别及对应左/右 CAS 资产解析（含单侧缺失回退）；
     - `Carry → WallDrag → Fling` 跨状态流转期间 `Status.Grabbed`、视角覆写零空窗期，且 `WallDrag` 不触发特写运镜；
     - `Carry` 期间松开技能键立即中止飞行并直甩（不进入分镜 2/3 特写）；
     - `WallDrag` 期间松开技能键触发 `EWallGrindEndReason::ReleasedByAttacker`、产出实时快照并转入 `Fling`；
     - `Fling` 分镜 2（特写 1）→ 物理击飞释放 → 分镜 3（特写 2 + 留空收势槽位安全跳过）的镜头句柄切换与配对回收（正常结束与任意时刻 `AbortSession` 均零残留）；
     - `CAS_WallDrag_DragStart` 的 `WallDragCarry` 外源轨迹门控识别；
     - 保留并迁移原选人过滤、3D 表面标架偏移、安全甩飞方向与未命中不进冷却测试。
2. **编译与资产验证**：
   - 全量编译 `YanGameEditor Win64 Development` 无警告/错误；
   - 运行上述 WallDrag 专项 Automation Tests 全部通过；
   - 所有通过 Unreal MCP 修改的资产均重新读回校验无空引用。
3. **联机 PIE 验证**：交付后由用户在编辑器中执行双端 PIE 实测（含左右两侧贴墙摩擦、镜像动画校验、按住/松开 F 提前甩出、分镜 2 0.5s 特写 → 物理击飞 → 分镜 3 抛出第一瞬间特写衔接、以及 B 端 Break 脱离）。
