---
name: ue-contextual-animation
description: "在编写、配置或调试基于虚幻引擎 ContextualAnimation（CAS）插件的多角色同步交互动画时使用：处决、开门、上下车、攀爬交互、双人/多人协同动作、对齐与 Motion Warping、动态 IK 目标、选择条件、多阶段 Section 切换、迟到加入（Late Join）、提前退出（Early Out）、动态动画覆写及多人网络同步。当用户提及 'ContextualAnimation'、'ContextualAnim'、'CAS'、'UContextualAnimSceneAsset'、'UContextualAnimSceneActorComponent'、'UContextualAnimRolesAsset'、'FContextualAnimSceneBindings'、'FContextualAnimSceneBindingContext'、'UContextualAnimSelectionCriterion'、'IContextualAnimActorInterface'、'IContextualAnimOverrideInterface'、'StartContextualAnimScene'、'TransitionContextualAnimScene'、'LateJoinContextualAnimScene'、'EarlyOutContextualAnimScene'、'AnimNotifyState_IKWindow' 或 'AnimNotifyState_EarlyOutContextualAnimWindow' 时也可使用。底层蒙太奇与动画图参见 unreal-animation；网络复制与 RPC 机制参见 ue-networking-replication；GAS 技能集成参见 ue-gameplay-abilities。"
metadata:
  version: "1.0.0"
  engine: "5.8"
---

<a id="ue-contextual-animation"></a>
# UE Contextual Animation (CAS)

目标引擎：**UE 5.8**。以下所有 API、结构体、网络行为与弃用项均针对 UE 5.8 源码（`Plugins/Experimental/Animation/ContextualAnimation`）逐一验证。

Contextual Animation System（简称 **CAS**）是 Epic 的数据驱动多角色同步交互动画插件（UE 5.8 中仍标记为 `Experimental`）。它围绕**角色定义（Roles）**、**场景资产（SceneAsset）**、**选择条件（Selection Criteria）**、**运动扭曲（Motion Warping）**与**动态 IK（IK Rig）**，将多个 Actor（如玩家与敌人、玩家与载具/门/机关）的空间对齐、蒙太奇同步播放、碰撞/移动状态接管及多人复制封装为统一框架。

- **Build.cs 模块名**：`"ContextualAnimation"`（编辑器模块：`"ContextualAnimationEditor"`）
- **必需插件依赖**：`ContextualAnimation`、`MotionWarping`、`IKRig`
- **公共头文件路径**：`Plugins/Experimental/Animation/ContextualAnimation/Source/ContextualAnimation/Public/`
- **日志类别**：`LogContextualAnim`
- **控制台变量前缀**：`a.ContextualAnim.`

<a id="context"></a>
## 背景与快速导航

如果项目中存在 `.agents/ue-project-context.md`，先读取它以了解模块名、网络模型和项目约定；若不存在则直接继续。

| 请求是关于…… | 前往 |
|---|---|
| 何时使用 CAS vs 普通 Montage / Sequencer | [何时使用 CAS](#when-to-use-cas) |
| 启用插件、Build.cs、Actor 组件要求 | [设置与依赖](#setup) |
| Roles、SceneAsset、Section、AnimSet、Bindings 关系 | [核心架构与数据分层](#architecture) |
| 条件筛选、多套变体选择与创建 Bindings | [绑定创建与选择条件](#bindings-and-criteria) |
| 启动、Late Join、Section 切换、Early Out、退出恢复 | [运行时生命周期](#runtime-lifecycle) |
| WarpPoint 模式、Motion Warping、跳过多余接近段 | [空间对齐与 Motion Warping](#alignment-and-warping) |
| IK Rig 目标自动生成、IKWindow 与 Alpha 曲线 | [动态 IK 目标](#dynamic-ik-targets) |
| 碰撞忽略/通道/Profile 与 CMC 移动旋转备份恢复 | [碰撞与移动状态管理](#collision-and-movement) |
| 按角色体型/装备动态替换动画与对齐轨道 | [运行时动态覆写](#runtime-override) |
| Push Model 复制、Leader 转发、客户端发起与预测结束 | [网络复制架构](#networking) |
| UE 5.7–5.9 已弃用 API 替换对照 | [已弃用 API](#deprecated-apis) |
| 源码级高频踩坑与排错 | [常见错误](#common-mistakes) |

完整可复用 C++ 代码模板见 [contextual-animation-recipes.md](references/contextual-animation-recipes.md)；数据模型字段、工具库、CVars 与编辑器制作清单见 [contextual-animation-reference.md](references/contextual-animation-reference.md)。

---

<a id="when-to-use-cas"></a>
## 何时使用 CAS

| 场景 | 推荐方案 |
|---|---|
| 单角色独立技能/受击/翻滚，无精确多角色空间对齐需求 | 普通 `UAnimMontage` + GAS / 动画蓝图 |
| 过场演出、镜头轨道、固定关卡编排 | Level Sequence（Sequencer） |
| 玩家与可交互物（开门、坐椅、上下车、攀爬障碍、操作机关）需按相对方位选动画并精准对齐 | **ContextualAnimation (CAS)** |
| 多角色实时协同/对抗动作（背刺、处决、抱摔、双人合击、救援）需同步蒙太奇 + 动态 IK 贴合 | **ContextualAnimation (CAS)** |
| 多阶段循环交互（进入 → 循环操作 → 退出）且支持迟到加入或玩家移动提前打断 | **ContextualAnimation (CAS)** |

---

<a id="setup"></a>
## 设置与依赖

### 1. 插件与模块配置

在 `.uproject` 或插件 `.uplugin` 中启用 `ContextualAnimation`（会自动拉起 `MotionWarping` 与 `IKRig`）。在游戏模块的 `*.Build.cs` 中添加：

```csharp
PublicDependencyModuleNames.AddRange(new string[]
{
    "ContextualAnimation",
    "MotionWarping",
    "IKRig",
    "GameplayTags"
});
```

### 2. 参与 Actor 的组件要求

| 参与角色类型 | 必需组件 / 接口 | 说明 |
|---|---|---|
| **所有参与 Actor**（含静态交互物） | `UContextualAnimSceneActorComponent` | **硬性要求**。`CheckConditions` / `BindActorToRole` 会检查该组件，缺失则绑定直接失败。组件默认 `SetIsReplicatedByDefault(true)`，无需 Tick。 |
| **需要空间对齐的角色** | `UMotionWarpingComponent`（且 Actor 需继承 `ACharacter`） | `AddOrUpdateWarpTargets` 内部会 `Cast<ACharacter>(GetOwner())` 并查找 `UMotionWarpingComponent`。 |
| **需要播放蒙太奇的非 `ACharacter` Actor**（如门、载具） | `USkeletalMeshComponent` 或实现 `IContextualAnimActorInterface` | `UContextualAnimUtilities::TryGetSkeletalMeshComponent` 优先查 `ACharacter::GetMesh()`，其次查 `IContextualAnimActorInterface::Execute_GetMesh`，最后 `FindComponentByClass<USkeletalMeshComponent>()`。 |
| **需要动态 IK 贴合的角色** | 动画蓝图中的 IK Rig 节点读取 `IIKGoalCreatorInterface` | `UContextualAnimSceneActorComponent` 已实现 `IIKGoalCreatorInterface::AddIKGoals_Implementation`，在动画图中将其作为 Goal Creator 接入即可。 |

---

<a id="architecture"></a>
## 核心架构与数据分层

CAS 将**静态资产描述**与**运行时实例绑定**严格分离：

```text
资产层 (DataAssets)
UContextualAnimRolesAsset (定义 Role 列表：如 Attacker / Defender 或 Character / Door)
        │
        ▼
UContextualAnimSceneAsset (场景资产：PrimaryRole、CollisionBehaviors、IKTargetParams、全局设置)
  └── Sections: TArray<FContextualAnimSceneSection> (阶段：如 Intro / Loop / Outro；含 WarpPointDefinitions、bSyncAnimations)
        └── AnimSets: TArray<FContextualAnimSet> (同阶段变体：如 左侧进入 / 右侧进入；含 RandomWeight、预计算 WarpPoints)
              └── Tracks: TArray<FContextualAnimTrack> (每个 Role 的轨道：Animation、SelectionCriteria、MovementMode、AlignmentData、IKTargetData)

运行时层 (Transient / Replicated)
FContextualAnimSceneBindingContext (Actor + 可选 ExternalTransform / ExternalVelocity / ExternalGameplayTags)
        │  TryCreateBindings()
        ▼
FContextualAnimSceneBindings (Id + SceneAsset + TArray<FContextualAnimSceneBinding> + 可选 OverrideProvider)
        │  StartContextualAnimScene()
        ▼
UContextualAnimSceneActorComponent (每个参与 Actor 各持有一份 Bindings 副本；由发起者/SyncLeader 负责复制驱动)
```

### 关键概念区分：`PrimaryRole` vs `SyncLeader`

这是阅读和调试 CAS 时最容易混淆的一点：

- **`PrimaryRole`**（在 `UContextualAnimSceneAsset` 中配置）：**空间参考基准**。SelectionCriteria（如 TriggerArea、Cone、Distance）与 `EContextualAnimWarpPointDefinitionMode::PrimaryActor`/`Socket` 均以 `PrimaryRole` 为原点计算。交互物场景中通常是静态物体（如 `Door`/`Car`）；双人战斗中通常是受击者或主控方。
- **`SyncLeader`**（`FContextualAnimSceneBindings::GetSyncLeader()`）：**蒙太奇时间同步与网络事件转发的领导者**。在 UE 5.8 源码中，`GetSyncLeader()` 默认返回 **第一个 `Role != PrimaryRole` 的 Secondary 绑定**！
  - 当 Section 开启 `bSyncAnimations = true` 时，非 Leader 的成员会调用 `MontageInstance->MontageSync_Follow(LeaderMontageInstance)` 跟随 Leader 的蒙太奇进度。
  - `LateJoinContextualAnimScene` 和 `TransitionContextualAnimScene` 在 Authority 侧会自动将请求重定向给 `SyncLeader` 的 `UContextualAnimSceneActorComponent` 执行。

---

<a id="bindings-and-criteria"></a>
## 绑定创建与选择条件

### 1. 创建绑定（`FContextualAnimSceneBindings`）

所有交互均从构建 `FContextualAnimSceneBindings` 开始：

- **双角色快捷重载**（仅当 `RolesAsset->Roles.Num() <= 2` 时有效）：
  ```cpp
  FContextualAnimSceneBindings::TryCreateBindings(SceneAsset, SectionIdx, PrimaryCtx, SecondaryCtx, OutBindings);
  ```
- **通用多角色重载**（按 `TMap<FName, FContextualAnimSceneBindingContext>` 映射 Role → Context）：
  ```cpp
  FContextualAnimSceneBindings::TryCreateBindings(SceneAsset, SectionIdx, RoleToContextMap, OutBindings);
  // 或指定具体 AnimSetIdx：
  FContextualAnimSceneBindings::TryCreateBindings(SceneAsset, SectionIdx, AnimSetIdx, RoleToContextMap, OutBindings);
  ```

### 2. 条件筛选与加权随机机制

调用不指定 `AnimSetIdx` 的 `TryCreateBindings` 时，内部调用 `FindAnimSet`：
1. 遍历该 Section 下的全部 `AnimSets`，对每个 `AnimSet` 执行 `CheckConditions`。
2. `CheckConditions` 会先检查 `PrimaryRole`（将 Primary 同时作为 Primary 和 Querier 传入，因此 Primary 自身轨道也可以挂载条件），再检查所有 Secondary Role。
3. 每个 Role 必须拥有 `UContextualAnimSceneActorComponent`、在 `AnimSet` 中存在对应 `FContextualAnimTrack`、且通过该 Track 上的全部 `SelectionCriteria`（AND 逻辑）。
4. 通过检验的角色数必须 `>= GetNumMandatoryRoles(SectionIdx, AnimSetIdx)`（未勾选 `bOptional` 的 Track 均为必选）。
5. 若有多个 `AnimSet` 同时通过，先 `Algo::RandomShuffle` 打乱顺序，再按每个 `FContextualAnimSet::RandomWeight` 进行加权随机抽取。

### 3. 内置 Selection Criteria

均继承自 `UContextualAnimSelectionCriterion`（`EditInlineNew`，直接配置在 `FContextualAnimTrack::SelectionCriteria` 中），带有 `Type`（`Spatial` / `Other`，供 AI 查询过滤用）：

| 类名 | 作用 | 关键属性 |
|---|---|---|
| `UContextualAnimSelectionCriterion_TriggerArea` | 检查 Querier 是否位于 Primary 局部空间的多边形棱柱区域内 | `PolygonPoints`（默认 4 点矩形）、`Height` |
| `UContextualAnimSelectionCriterion_Cone` | 检查距离与夹角锥形区域 | `Mode`（`ToPrimary` / `FromPrimary`）、`Distance`、`HalfAngle`、`Offset` |
| `UContextualAnimSelectionCriterion_Distance` | 检查 Primary 与 Querier 之间的距离范围 | `Mode`（`Distance_2D` / `Distance_3D`）、`MinDistance`、`MaxDistance` |
| `UContextualAnimSelectionCriterion_Blueprint` | 蓝图可扩展条件基类 | 覆写 `BP_DoesQuerierPassCondition(Primary, Querier)` |

> **提示**：`FContextualAnimSceneBindingContext` 支持传入 `ExternalTransform`、`ExternalVelocity` 和 `ExternalGameplayTags`（或通过 `AddGameplayTag` 注入），自定义 Criterion 可直接通过 `Querier.HasMatchingGameplayTag(...)` 实现基于状态/阵营/装备的筛选，无需强耦合具体 Actor 类。

---

<a id="runtime-lifecycle"></a>
## 运行时生命周期

### 1. 启动交互：`StartContextualAnimScene`

```cpp
// 在发起者（通常是玩家角色或服务器端控制者）的 UContextualAnimSceneActorComponent 上调用
bool bStarted = InitiatorSceneComp->StartContextualAnimScene(Bindings);
// 或附带运行时外部 WarpTarget 覆盖：
bool bStarted = InitiatorSceneComp->StartContextualAnimScene(Bindings, ExternalWarpTargets);
```

- **Authority**：计算 `WarpPoints` → 若资产开启 `bFindIdealAnimStartTime` 则基于发起者位置计算 `IdealStartTime` → 自身与所有参与成员调用 `JoinScene` → 填充 `RepBindings` 并 `MARK_PROPERTY_DIRTY_FROM_NAME` + `ForceNetUpdate()`。
- **AutonomousProxy**：自动发送 `ServerStartContextualAnimScene(InBindings)` Reliable Server RPC（注意：该 RPC 不带 `ExternalWarpTargets` 参数，若需要外部 WarpTarget，应在服务端构建并调用 `StartContextualAnimScene`）。

### 2. 迟到加入：`LateJoinContextualAnimScene`

- 仅限 **Authority** 调用，内部自动转发至 `SyncLeader`。
- **源码限制**：当前版本（UE 5.8）迟到加入固定绑定到 `SectionIdx = 0, AnimSetIdx = 0`，且播放动画时 `bSyncPlaybackTime = false`。
- 将新 Actor 加入所有现有成员的 `Bindings`，对新 Actor 执行 `LateJoinScene`，并通过 `RepLateJoinData` 复制到各客户端。

### 3. 阶段切换：`TransitionContextualAnimScene` vs `TransitionSingleActor`

| API | 作用范围 | 权限要求 | 说明 |
|---|---|---|---|
| `TransitionContextualAnimScene(SectionName [, AnimSetIdx] [, ExternalWarpTargets])` | **全员切换** | 仅 Authority（自动转发至 SyncLeader） | 不传 `AnimSetIdx` 时调用 `Bindings.FindAnimSetForTransitionTo(NewSectionIdx)` 自动重选最优 AnimSet；触发 `RepTransitionData` 同步给所有客户端。 |
| `TransitionSingleActor(SectionIdx [, AnimSetIdx] [, ExternalWarpTargets])` | **仅当前 Actor** | 仅 Authority | 仅更新自身 `OwnerBinding` 的 Track（UE 5.7+ 起 `SectionIdx`/`AnimSetIdx` 按每个 `FContextualAnimSceneBinding` 独立存储），触发 `RepTransitionSingleActorData`。适合循环交互中某一方先退出或切分支。 |

### 4. 提前退出与正常结束

- **手动提前退出**：`EarlyOutContextualAnimScene(bool bStopEveryone = false)`。
  - Authority 直接对所有成员（若 `bStopEveryone`）及自身调用 `LeaveScene()`，并设置 `RepTransitionSingleActorData.SectionIdx = MAX_uint8`、`AnimSetIdx = MAX_uint8`、重置其余 Rep 数据并标记脏。
  - AutonomousProxy 本地先 `LeaveScene()` 保证手感响应，同时发 `ServerEarlyOutContextualAnimScene(bStopEveryone)`。
- **输入打断窗口**：在蒙太奇末尾添加 `UAnimNotifyState_EarlyOutContextualAnimWindow`（可配 `bStopEveryone`）。在其 `NotifyTick` 中，若本地控制的 `ACharacter` 存在非零 `GetLastInputVector()`，会自动调用 `EarlyOutContextualAnimScene(bStopEveryone)`。
- **蒙太奇自然结束 / 被打断**：`OnMontageBlendingOut` 触发 → 从 `AnimsPlayed` 移除该 Montage → 仅当 `AnimsPlayed.Num() == 0` 且 `CanLeaveScene(*Binding)` 返回 `true` 时才调用 `LeaveScene()`。
  - 若蒙太奇循环播放（未 BlendOut），每次到达末尾触发 `OnMontageReachedEndDelegate(SceneComp, Montage, LoopCounter)`。
- **离开清理（`LeaveScene`）**：`OnPreLeaveScene` → 解绑并停止当前蒙太奇 → 解绑 `OnTickPose` → `RestoreCollisionState` → `RestoreMovementState` → 移除 `WarpTargetNamesCache` 中登记的 WarpTarget → 清空 `IKTargets` → 通知其他成员 `OtherActorLeftScene` → `OnLeaveScene` → 重置 `Bindings` → 广播 `OnLeftSceneDelegate`。
- **销毁安全**：组件 `EndPlay` 时若 CVar `a.ContextualAnim.LeaveSceneOnEndPlay` 为真（默认 `true`）且处于活跃场景中，会自动调用 `LeaveScene()`。

### 5. `UContextualAnimSceneActorComponent` 虚函数扩展点

子类化 `UContextualAnimSceneActorComponent` 可覆写以下虚函数，而不必修改引擎源码：
- `OnJoinScene(const FContextualAnimSceneBinding& Binding)`
- `OnLateJoinScene(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx)`
- `OnTransitionScene(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx)`
- `OnTransitionSingleActor(const FContextualAnimSceneBinding& Binding, int32 SectionIdx, int32 AnimSetIdx)`
- `CanLeaveScene(const FContextualAnimSceneBinding& Binding)`（返回 `false` 可阻止蒙太奇 BlendOut 时自动离开场景，例如等待手动 Transition）
- `OnPreLeaveScene(const FContextualAnimSceneBinding& Binding)`
- `OnLeaveScene(const FContextualAnimSceneBinding& Binding)`
- `OtherActorLeftScene(AActor& Actor)`
- `SetCollisionState` / `RestoreCollisionState`
- `PlayAnimation_Internal` / `AddOrUpdateWarpTargets`

---

<a id="alignment-and-warping"></a>
## 空间对齐与 Motion Warping

### 1. Warp Point 计算模式（`EContextualAnimWarpPointDefinitionMode`）

在 `FContextualAnimSceneSection::WarpPointDefinitions` 中配置，每个 `WarpTargetName` 必须与蒙太奇内 Motion Warping Notify 的 Warp Target Name 一致：

| 模式 | 计算方式 | 典型用途 |
|---|---|---|
| `PrimaryActor` | 取 Primary Actor 的世界 Transform（叠加其 `SceneActorComponent::AlignmentOffset`） | 交互静态物体、以固定点为基准的动作 |
| `Socket` | 取 Primary Actor 网格上指定 `SocketName` 的世界 Transform | 用同一套动画适配不同尺寸的交互物（不同高度的墙、门、桌） |
| `Custom` | 以 `Params.Origin` 角色为起点；若开启 `bAlongClosestDistance`，则沿到 `Params.OtherRole` 的方向按 `Params.Weight`（0~1）插值定位 | 双人动态对战/处决，在两人之间某权重位置会合 |

### 2. 运行时对齐公式与外部覆盖

`AddOrUpdateWarpTargets` 对每个 `WarpPoint`：
1. 查找当前蒙太奇中对应 `WarpPoint.Name` 的 Warp Window 的 `EndTime`。
2. 查询 `Asset->GetAlignmentTransform(*Binding, Bindings, WarpPoint.Name, EndTime)`，得到角色在同步帧相对 WarpPoint 的局部变换。
3. 将 `TransformRelativeToWarpPoint * WarpPoint.Transform` 注册到 `UMotionWarpingComponent::AddOrUpdateWarpTargetFromTransform`，并将名称记录进 `WarpTargetNamesCache`。
4. 若传入了 `ExternalWarpTargets`（`TArray<FContextualAnimWarpTarget>`），匹配 `WarpTarget.Role == Role` 的条目会直接覆盖/追加对应 Warp Target。

> **离线预计算 vs 运行时采样**：`UContextualAnimSceneAsset::bPrecomputeAlignmentTracks` 默认为 `false`（运行时按需计算），开启后会在编辑器保存/生成时按 `SampleRate`（默认 15 FPS）将对齐轨道烘焙到 `FContextualAnimTrack::AlignmentData`。

### 3. 跳过多余接近段（Ideal Anim Start Time）

在 `UContextualAnimSceneAsset` 上开启 `bFindIdealAnimStartTime = true`（配合 `FindIdealStartTimeMargin`，默认 `0.2f` 秒）：
- 启动时根据发起者到第一个 Warp Point 的实际 2D 距离与动画中 `T=0` 到 `WarpEndTime` 的距离对比，以 30 FPS 步进搜索匹配距离的时间点作为 `IdealStartTime`。
- 搜索上限硬性截断在 `WarpEndTime - FindIdealStartTimeMargin`，保证 Motion Warping 仍有足够窗口修正剩余误差。
- 该 `IdealStartTime` 由发起者算一次后同步给所有参与角色使用，确保多角色保持时间对齐。

---

<a id="dynamic-ik-targets"></a>
## 动态 IK 目标

CAS 通过 `IKRig` 实现角色手脚/部位与另一角色骨骼的精准贴合：

1. **配置**：在 `UContextualAnimSceneAsset::IKTargetParams` 中按 Role 配置 `FContextualAnimIKTargetDefinition`：
   - `GoalName`：IK Rig 中的 Goal 名称。
   - `BoneName`：当前角色驱动该 Goal 的骨骼。
   - `Provider`：
     - `Autogenerated`（默认）：编辑器离线采样本角色 `BoneName` 相对目标角色 `TargetBoneName` 的变换并存入 `IKTargetData`；运行时每帧乘以目标角色当前骨骼世界变换。
     - `Bone`：运行时直接读取目标角色 `TargetBoneName` 的 Socket 世界变换。
   - `TargetRoleName` & `TargetBoneName`：被贴合的目标角色及其骨骼/Socket。
2. **Alpha 控制（`EContextualAnimIKTargetAlphaProvider`）**：
   - `AnimNotifyState`（默认）：在蒙太奇上放置 `UAnimNotifyState_IKWindow`（`GoalName` 需匹配，支持 `BlendIn` / `BlendOut` 曲线）。
   - `Curve`：读取蒙太奇中与 `GoalName` 同名的动画曲线值。
   - `None`：全程 Alpha = 1。
3. **更新时机**：播放动画时组件自动绑定 `SkelMeshComp->OnTickPose`，在每帧骨骼 Pose 求值前调用 `UpdateIKTargets()` 填充 `IKTargets`；动画蓝图的 IK Rig 节点通过 `IIKGoalCreatorInterface::AddIKGoals` 消费这些 World Space Goals。
   - 若目标角色应该播放蒙太奇但尚未开始播放（常见于多人客户端启动时差），CAS 会自动将该帧 Alpha 置 0，防止 IK 瞬拉。

---

<a id="collision-and-movement"></a>
## 碰撞与移动状态管理

进入场景时，组件会自动备份到 `CharacterPropertiesBackup`，并在 `LeaveScene()` 时完整恢复：

### 碰撞行为（`UContextualAnimSceneAsset::CollisionBehaviors`）

支持组合配置多条 `FContextualAnimCollisionBehaviorParams`：
- `IgnoreActorWhenMoving`：对场景中所有其他 Actor 调用根组件的 `IgnoreActorWhenMoving(Other, true)`，并自动监听对方 `OnEndPlay` 移除引用，防止 `MoveIgnoreActors` 硬引用导致流送/GC 泄漏。
- `IgnoreChannels`：按 Role 忽略指定 `ECollisionChannel` 列表，退出时恢复原响应。
- `CollisionProfile`：按 Role 切换根组件的 `FCollisionProfileName`，退出时恢复原 `FCollisionResponseContainer`。

### 移动与旋转接管（`SetMovementState` / `RestoreMovementState`）

- **单轨道配置（`FContextualAnimTrack`）**：
  - `bChangeMovementMode`（默认 `true`）：切换 `UCharacterMovementComponent` 到 `MovementMode`（默认 `MOVE_Walking`，支持 `MOVE_Custom` + `CustomMovementMode`）。恢复时特别保护了 AI 的 `MOVE_Walking` / `MOVE_NavWalking` 切换。
  - `bControlCharacterRotation`（默认 `true`）：备份并关闭 `bAllowPhysicsRotationDuringAnimRootMotion`、`bUseControllerDesiredRotation`、`bOrientRotationToMovement`，使交互期间完全由 Root Motion 控制朝向。
  - 自动关闭 `UpdatedPrimitive` 的物理模拟，退出时恢复。
- **全局资产配置（`UContextualAnimSceneAsset`）**：
  - `bIgnoreClientMovementErrorChecksAndCorrection`（默认 `true`）：交互期间抑制客户端移动纠偏回拉。
  - `bDisableMovementReplicationForSimulatedProxy`（默认 `false`）：仅对 Authority 侧远程为 `ROLE_SimulatedProxy` 的 NPC 临时关闭移动复制。

---

<a id="runtime-override"></a>
## 运行时动态覆写（`IContextualAnimOverrideInterface`）

当同一套交互需要按角色体型、装备、武器或化妆品在运行时替换动画资产时，无需复制多份 `UContextualAnimSceneAsset`：

1. 实现 `IContextualAnimOverrideInterface`，覆写纯虚函数：
   ```cpp
   virtual bool GetCASAnimationDataOverride(
       const FContextualAnimSceneBinding& InBinding,
       const FContextualAnimSceneBindings& InBindings,
       const FContextualAnimTrack& InAnimTrack,
       FContextualAnimationOverrideData& OutData) override;
   ```
   若需修改动画，填入新的 `OutData.AnimSequence`（及可选 `MeshToScene`）并返回 `true`。
2. 创建 `Bindings` 后，调用 `Bindings.SetOverrideProvider(ProviderObject)`（或蓝图 `BP_AddContextualAnimationOverrideProvider`），随后调用 `Bindings.UpdateBindingOverridesIfNeeded()`（`StartContextualAnimScene` / `OnRep_Bindings` / `Transition*` 中也会自动调用）。
3. 覆写后，若 `OutData` 未提供预烘焙数据，系统会通过 `UContextualAnimUtilities::GenerateAlignmentTrack` 与 `GenerateIKTargetTrack` 按需为该 Binding 重新生成对齐和 IK 轨道，并将结果缓存在 `FContextualAnimSceneBinding` 实例中（不污染共享的 `SceneAsset`）。
4. 编辑器预览同样支持：在 `SceneAsset` 的 `PreviewOverrideProvider` 指定实现类，可覆写 `GetCASAnimActorPreviewDataOverrideForRole` 和 `OnCASPreviewActorSpawned`。

---

<a id="networking"></a>
## 网络复制架构

CAS 采用 **Push Model（`bIsPushBased = true`）** 与 **单点发起复制（Initiator / Leader Broadcast）** 模型：

- **4 个复制属性**（均继承 `FContextualAnimRepData`，携带自增 `uint8 RepCounter` 确保即使连续两次数据完全相同也会触发 `OnRep`）：
  1. `RepBindings`（`OnRep_Bindings`）：启动交互，仅由发起者复制；客户端 `OnRep` 时会本地调用 `UpdateBindingOverridesIfNeeded()`，并通知所有其他参与成员执行 `JoinScene`。
  2. `RepLateJoinData`（`OnRep_LateJoinData`）：迟到加入，由 SyncLeader 复制；客户端同步将新 Actor 加入所有成员的 `Bindings` 并执行 `LateJoinScene`。
  3. `RepTransitionData`（`OnRep_TransitionData`）：全员切 Section，由 SyncLeader 复制。
  4. `RepTransitionSingleActorData`（`OnRep_RepTransitionSingleActor`）：单角色切 Section 或结束通知（当 `SectionIdx == MAX_uint8 && AnimSetIdx == MAX_uint8` 时代表退出场景）。
- **客户端预测退出**：SimulatedProxy 也会监听本地 `OnMontageBlendingOut`，在蒙太奇播完时提前执行 `LeaveScene()`，避免等服务器网络包造成尾帧卡顿；随后收到 `RepTransitionSingleActorData` 时因 `Bindings.GetID()` 已清空会安全忽略。

---

<a id="deprecated-apis"></a>
## 已弃用 API（请勿使用）

| 已弃用符号 | 替代方案 | 来源（UE 5.8 头文件） |
|---|---|---|
| `FContextualAnimSceneBindings(SceneAsset, SectionIdx, AnimSetIdx)` | `FContextualAnimSceneBindings(SceneAsset)`（`SectionIdx`/`AnimSetIdx` 已下沉到每个 `FContextualAnimSceneBinding`） | `UE_DEPRECATED(5.7)` — `ContextualAnimTypes.h` |
| `FContextualAnimSceneBindings::GetSectionIdx()` / `GetAnimSetIdx()` | `Binding.GetSectionIdx()` / `Binding.GetAnimSetIdx()` | `UE_DEPRECATED(5.7)` — `ContextualAnimTypes.h` |
| `FContextualAnimSceneBindings::CalculateWarpPoints(OutWarpPoints)` | `CalculateWarpPoints(OutWarpPoints, SectionIdx)` | `UE_DEPRECATED(5.7)` — `ContextualAnimTypes.h` |
| `FContextualAnimSceneBindings::ShouldSyncAnimation()` | `ShouldBindingSyncAnimation(Binding)` | `UE_DEPRECATED(5.7)` — `ContextualAnimTypes.h` |
| `UContextualAnimUtilities::BP_SceneBindings_CalculateWarpPoints` | `BP_SceneBindings_CalculateWarpPointsForSectionAtIndex` | `UE_DEPRECATED(5.7)` — `ContextualAnimUtilities.h` |
| `UContextualAnimUtilities::BP_SceneBindings_AddOrUpdateWarpTargetsForBindings` | `BP_SceneBindings_AddOrUpdateWarpTargetsForSectionAtIndex` | `UE_DEPRECATED(5.7)` — `ContextualAnimUtilities.h` |
| `UContextualAnimUtilities::BP_SceneBindings_GetSectionAndAnimSetIndices` / `Names` | `BP_SceneBinding_GetSectionAndAnimSetIndices` / `BP_SceneBindings_GetSectionAndAnimSetNamesFromBinding` | `UE_DEPRECATED(5.7)` — `ContextualAnimUtilities.h` |
| `UContextualAnimSceneAsset::CollisionBehavior_DEPRECATED` / `GetCollisionBehavior()` | `CollisionBehaviors` 数组 / `GetCollisionBehaviors()` | `UE_DEPRECATED(5.9)` — `ContextualAnimSceneAsset.h` |
| `FContextualAnimStartSceneParams` / `UContextualAnimSceneAsset::Query` / `OnJoinedScene` / `OnLeftScene` | `FContextualAnimSceneBindings::TryCreateBindings` + `StartContextualAnimScene` + `OnJoinedSceneDelegate` / `OnLeftSceneDelegate` | 源码标注 `@TODO: Will go away in the future` |

---

<a id="common-mistakes"></a>
## 常见错误

**1. 参与交互的静态物体/NPC 忘记挂 `UContextualAnimSceneActorComponent`：**
`CheckConditions` 和 `BindActorToRole` 要求**每一个参与 Role 的 Actor**（包括不会播放动画的门、箱子、椅子）都必须挂载 `UContextualAnimSceneActorComponent`，否则 `TryCreateBindings` 静默返回 `false`（打开 `LogContextualAnim Verbose` 可见 `Missing ContextualAnimSceneActorComponent`）。

**2. 在 `FContextualAnimTrack::Animation` 里填了 `UAnimSequence` 而非 `UAnimMontage`：**
虽然字段类型是 `UAnimSequenceBase*`，但 UE 5.8 中 `PlayAnimation_Internal` 直接执行 `Cast<UAnimMontage>(Animation)`（源码有 `@TODO: Add support for dynamic montage`）。填入普通 `UAnimSequence` 会导致 `Cast` 返回 `nullptr`，角色原地不动且不触发结束回调。**务必使用 `UAnimMontage`**。

**3. 以为 `AddOrUpdateWarpTargets` 只会清理 CAS 自己添加的 WarpTarget：**
`AddOrUpdateWarpTargets` 开头直接调用了 `MotionWarpComp->RemoveAllWarpTargets()`！如果角色同时使用其他系统的 Motion Warping 目标，进入或切换 CAS Section 时会被清空；离开时 `LeaveScene` 则只移除 `WarpTargetNamesCache` 中的目标。

**4. 在客户端调用 `TransitionContextualAnimScene` / `TransitionSingleActor` / `LateJoinContextualAnimScene`：**
这三个函数开头均硬性检查 `if (!GetOwner()->HasAuthority()) return false;`，**没有自动 Server RPC**（只有 `StartContextualAnimScene` 和 `EarlyOutContextualAnimScene` 提供了 AutonomousProxy → Server RPC）。客户端要切 Section 必须自己发业务 Server RPC。

**5. 客户端调用 `StartContextualAnimScene(Bindings, ExternalWarpTargets)` 期望 `ExternalWarpTargets` 生效：**
AutonomousProxy 走的是 `ServerStartContextualAnimScene(InBindings)`，该 RPC **不传递 `ExternalWarpTargets`**，服务端转发调用时传的是空数组 `{}`。凡是需要 `ExternalWarpTargets` 的交互，务必在服务端发起。

**6. 在 `RolesAsset` 中有超过 2 个 Role 时调用双角色版 `TryCreateBindings`：**
即使第 3 个 Role 标记为 `bOptional = true`，双角色重载会检查 `if (Roles.Num() > 2) return false;`。只要 `RolesAsset` 定义了 3 个及以上 Role，必须使用 `TMap<FName, FContextualAnimSceneBindingContext>` 版本。

**7. 蒙太奇缺少对应名称的 Motion Warping Notify 或未启用 Root Motion：**
Warp Point 名称必须与蒙太奇内 `UAnimNotifyState_MotionWarping` 的 `WarpTargetName` 精确一致；并且蒙太奇所属动画必须勾选 `EnableRootMotion`，否则角色无法被拉齐到对齐点。

**8. 在循环/多阶段交互中，第一段蒙太奇 BlendOut 导致直接退出场景：**
如果希望前一段播完后停留并等待逻辑触发 `TransitionContextualAnimScene`，要么将蒙太奇设为循环 Section（监听 `OnMontageReachedEndDelegate`），要么子类化组件覆写 `CanLeaveScene` 在过渡期间返回 `false`。

---

<a id="related-skills"></a>
## 相关技能

- `unreal-animation` — 蒙太奇、AnimNotifyState、Sync Marker、IK Rig 与动画蓝图资产操作
- `ue-gameplay-abilities` — 在 GAS `UGameplayAbility` 中封装 CAS 交互、通过 GameplayTag 校验和同步结束
- `ue-networking-replication` — Push Model（`MARK_PROPERTY_DIRTY_FROM_NAME`）、`ENetRole`、Server RPC 与属性复制机制
- `ue-actor-component-architecture` — 自定义 `UContextualAnimSceneActorComponent` 子类与 `UINTERFACE` 实现规范
- `ue-gameplay-tags-messaging` — 配合 `FContextualAnimSceneBindingContext` 的 GameplayTag 筛选与事件解耦
