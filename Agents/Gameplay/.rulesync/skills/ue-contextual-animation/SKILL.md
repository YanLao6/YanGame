---
name: ue-contextual-animation
description: >-
  在编写、配置或调试基于虚幻引擎
  ContextualAnimation（CAS）插件的多角色同步交互动画时使用：处决、开门、上下车、攀爬交互、双人/多人协同动作、对齐与 Motion
  Warping、动态 IK 目标、选择条件、多阶段 Section 切换、迟到加入（Late
  Join）、提前退出（Early Out）、动态动画覆写及多人网络同步。当用户提及
  'ContextualAnimation'、'ContextualAnim'、'CAS'、'UContextualAnimSceneAsset'、'UContextualAnimSceneActorComponent'、'UContextualAnimRolesAsset'、'FContextualAnimSceneBindings'、'FContextualAnimSceneBindingContext'、'UContextualAnimSelectionCriterion'、'IContextualAnimActorInterface'、'IContextualAnimOverrideInterface'、'StartContextualAnimScene'、'TransitionContextualAnimScene'、'LateJoinContextualAnimScene'、'EarlyOutContextualAnimScene'、'AnimNotifyState_IKWindow'
  或 'AnimNotifyState_EarlyOutContextualAnimWindow' 时也可使用。底层蒙太奇与动画图参见
  unreal-animation；网络复制与 RPC 机制参见 ue-networking-replication；GAS 技能集成参见
  ue-gameplay-abilities。
targets:
  - '*'
claudecode:
  metadata:
    version: 1.0.0
    engine: '5.8'
---
# UE Contextual Animation (CAS)

这个插件要解决的核心问题是：多角色的交互动画。典型的场景比如处决动画，可交互物体，双人协作开门等。这类需求有以下三个共同的特征：

1. 参与者不止一个，需要在时间上同步，使动作对的上节拍。
2. 参与者在空间上需要按照预设的位置对齐。
3. 表演过程需要考虑网络同步。

ContextualAnimation插件就是解决上述几个问题的，期望提供一个通用的多角色交互动画框架。不过大致浏览了代码，个人感觉这个插件一般般，很多东西很临时，用起来比较别扭。适合作为交互动画、处决动画等的实现思路，如果要构建项目的多角色交互动画框架，这个插件作为参考非常合适

ContextualAnimScene和LevelSequence有相似之处，通过一个表演的脚本ContextualAnimSceneAsset，来让Actors按照设计，协作进行表演-比如处决，交互动画等等。但是我个人理解，ContextualAnimScene和LevelSequence相比，更加轻量，更偏向于运行时的表现。

LevelSequence的时间轴是通过SequencePlayer统一管理时间轴，统一驱动的，所有的Actors都像是被各自的Track所控制的提线木偶，在SequencePlayer的tick下严格的统一推进。

ContextualAnimScene则是没有这样一个统一的管理者，只有一个领舞的Leader，让各个参与者各自调用JoinScene，独立表演，自己tick，只是通过了MontageSync_Follow函数让动画可以基于Leader去播放。插件本身只是对现有的一些功能接口（MotionWarp等）做了一层包装，更适配于网络同步和运行时的需求。

比如处决表演，那就是处决者和被处决者，各自独立播放自己的动画，自己去通过MotionWarp移动到指定的位置上去。

## 表演的剧本

对于多角色互动动画，首先需要具有一个剧本，来说明各个演员需要在什么位置，播放什么动画，各自的行为如何，因此需要有一个资产来说明这些。在ContextualAnim插件里，剧本就是UContextualAnimSceneAsset，也就是上面第三步创建的。下面是最简单的说明，实际包含的数据更多，但是我认为了解各大概即可，要用的时候自己去看代码就行了。

```
UContextualAnimSceneAsset
└── Sections[]  (FContextualAnimSceneSection)        // 场景的"段"（类似 Montage Section）
    ├── bSyncAnimations                              // 本段内是否同步各 Role 的 Montage 时间
    ├── WarpPointDefinitions[]                       // 本段用到的 WarpPoint 定义
    └── AnimSets[] (FContextualAnimSet)              // 本段下的"变体集合"
        └── Tracks[] (FContextualAnimTrack)          // 每个 Role 一条 Track
            ├── Animation (UAnimSequenceBase*)       // 本 Track 用的 Montage
            ├── MovementMode / bChangeMovementMode   // 本段内的移动模式
            ├── bControlCharacterRotation            // 禁用物理/控制器旋转
            ├── bOptional                            // Role 是否可缺席
            └── SelectionCriteria[]                  // 触发条件
```

单个演员的表演
有了上面基础的概念，那么首先从单个角色的接口开始讲起。核心是 UContextualAnimSceneActorComponent 的三个接口：

1. UContextualAnimSceneActorComponent::JoinScene开始表演，这里主要做的事情就是播放动画，写入WarpTarget，改碰撞/移动状态。
2. UContextualAnimSceneActorComponent::HandleTransitionSelf在同一场景下，切换到新的Section/AnimSet，去更换动画，重算WarpTarget。
3. UContextualAnimSceneActorComponent::LeaveScene停止表演，停动画，清理WarpTarget，恢复移动/碰撞状态。

## 编辑器批量制作镜像 CAS 资产注意事项

1. **程序化创建 `UMirrorDataTable`**：不要通过 `UMirrorDataTableFactory` 调 `AssetTools.create_asset`（其 `ConfigureProperties()` 会弹出模态窗口阻塞脚本）；可直接以 `factory=None` 创建 `UMirrorDataTable` 资产，设置 `Skeleton`、`MirrorAxis`（`EAxis::X`）、`bMirrorRootMotion = true`，并通过 `DataTableFunctionLibrary.fill_data_table_from_json_string` 填入 `FMirrorTableRow`。
2. **中线骨骼必须自映射**：`UMirrorDataTable::FillMirrorBoneIndexes` 只会镜像表中存在且 `bEnabled = true` 的骨骼。除所有左右配对骨骼（`*_l` ↔ `*_r`）外，**中线骨骼（`root`、`pelvis`、`spine_*`、`neck_*`、`head` 等）必须显式映射为自身（`Name == MirroredName`）**，否则 `MirrorModifier.on_apply` 不会镜像躯干与骨盆旋转，导致左右手臂朝向扭曲；应用镜像后建议用 `AnimPoseExtensions.get_anim_pose_at_time` 校验关键骨骼世界坐标 X 分量精确取反。
3. **修改 CAS 轨道与 `MeshToScene` 后重算对齐数据**：`UContextualAnimSceneAsset::PreSave` 会自动调用 `PrecomputeData()` 重建 `AlignmentData` 与 `IKTargetData`；脚本修改 `Animation`/`SoftAnimation` 与 `MeshToScene`（镜像时将 `MeshToScene.Translation.X` 取反）后务必保存资产，使预计算对齐轨道同步刷新。
4. **多 CAS 共享 Montage 时先独立复制**：多个 CAS 共享同一受击方 Montage（如循环与终结共用受击 Montage）时，若需调整其中一个 CAS 的 `RateScale` 或 `bEnableAutoBlendOut`，必须先复制出独立 Montage 资产再修改，避免污染另一阶段的循环动画。
5. **Montage Slot 必须匹配项目 AnimBP（`FullBody` 而非 `DefaultSlot`）**：YanGame 角色通用动画蓝图 `ABP_Mannequin_Base` 仅包含 `FullBody`、`FullBodyMovement`、`UpperBody` 等命名槽位，**不存在 `DefaultSlot`**；若 CAS/技能 Montage 留在默认的 `DefaultSlot`，`FinishAsyncAnimLoad` 与 `Montage_Play` 均会静默成功但画面完全不播动作。制作或迁移 CAS 蒙太奇后务必核查全部轨的 `SlotAnimTracks[].SlotName == "FullBody"`。
6. **悬空/前扑/贴墙等全身 CAS 蒙太奇必须配置 `DisableLegIK = 1.0` 曲线（并在运行期同步覆写）**：`ABP_Mannequin_Base` 在 `Slot 'FullBody'` 之后串接了 `ABP_ItemAnimLayersBase::FullBody_SkeletalControls` 的 `LegIK`（`Alpha = 1 - Curve("DisableLegIK")`）、`FootPlacement` 与主图的 `ControlRig (CR_Mannequin_FootPlant)`（`ShouldEnableControlRig = DisableLegIK <= 0 && !UseFootPlacement`）。从 Control Rig / 外部烘焙的全身动作通常只驱动 FK 腿骨，而 `ik_foot_l/r` 停留在默认地面站姿，缺少 `DisableLegIK = 1.0` 曲线会导致人物无论在平地还是墙上都被强行拉成站立腿。除为全部相关 Montage 补齐 `[0, length] -> 1.0` 的 `DisableLegIK` 浮点曲线外，若需消除起播首帧与会话内热切混入间隙的 IK 回弹，可在 `OnTickPose`（位于 `TickAnimation` 之前）同步对 `OwnerAnimInstance` 及其 `USkeletalMeshComponent::GetLinkedAnimInstances()` 调用 `OverrideCurveValue(TEXT("DisableLegIK"), 1.0f)`（注意 `LegIK` 节点在 LinkedAnimInstance 内读取自身 proxy 的曲线，仅覆写主实例不会立刻生效）。

## 运行时会话内热切 CAS 资产注意事项

- **在同一会话内调用 `StartContextualAnimScene` 切换至新 `UContextualAnimSceneAsset` 时会先触发旧场景离场**：当角色已在活跃 CAS 中时，再次执行 `StartContextualAnimScene(NewBindings)` 或客户端复制到新 `SceneAsset` 触发 `JoinScene`，引擎内部会先对旧场景调用 `LeaveScene()` -> `OnLeaveScene()`，并广播 `OnLeftSceneDelegate`。如果组件在 `OnLeaveScene()` 中无条件清空会话门控字段（如 `ActivePairedSessionId` / `StartServerFrame` / `ExpirationServerFrame`），或外层 `UGameplayAbility` 在 `OnLeftSceneDelegate` 回调中直接 `EndAbility`，会导致热切换 CAS 瞬间误结束技能或丢失客户端帧门控。应当在组件侧维护切换守卫（例如 `bIsSwitchingPairedScene` / `IsSwitchingPairedScene()`）：服务端切换方法与客户端复制切换路径在调用 `StartContextualAnimScene` 前后用 `TGuardValue` 置位，使 `OnLeaveScene` 跳过会话门控清理，同时让外层技能在 `IsSwitchingPairedScene()` 为真时忽略这次旧场景的 `OnLeftSceneDelegate`。
- **异步 NetworkPhysics / ChaosMover 多人环境下不要仅靠服务端 `RepBindings` 驱动会话内 CAS 切换**：客户端物理帧通常领先服务端约一个 RTT（200~350ms），若只等服务端 `OnPostFinalize` 切换并复制 `RepBindings`，客户端视觉上会出现角色已贴墙滑行数百厘米却仍播平地动作的严重滞后，且短墙场景还可能被迟到的旧 `RepBindings` 覆盖回退。应在会话启动时把各分支 CAS 资产指针随组件复制并预先 `RequestAsyncLoad` 钉住防冷加载卡顿，客户端在 Leader 的 `OnMoverPostFinalize` 同帧随本地确定性同步态直接调用 `JoinScene` 本地热切（注意 `JoinScene` 为基类 `protected` 方法，需通过子类指针调用），在 `TryPlayReplicatedPairedScene` 收到同会话 `RepBindings` 时按当前本地 Mover 同步态去重并拦截过期包，同时在服务端重置 `RepBindings` 且清空 `ReplicatedPairedSessionId` 时兜底本地离场，防止客户端 `Bindings.GetID()` 本地重分配导致漏接 `EarlyOut`。
- **会话内热切 CAS 时在 `OnPreLeaveScene` 先用短时间停止旧蒙太奇以消除默认 `BlendOut` 拖影**：`UContextualAnimSceneActorComponent::JoinScene` 内部调用 `LeaveScene()` 时，会按旧蒙太奇默认 `GetDefaultBlendOutTime()`（常见为 0.25s）调用 `Montage_Stop`，即使新蒙太奇立即 `SetWeight(1.0f)`，旧蒙太奇仍会在同 Slot 残影混出。在 `OnPreLeaveScene`（且处于热切守卫态，同时确保 `CanLeaveScene` 在热切期返回 `false`）中先执行 `OwnerAnimInstance->Montage_Stop(0.02f, ActiveMontage)`，即可使 `LeaveScene()` 的 `GetCurrentActiveMontage()` 为空从而跳过 0.25s 慢混出，且新蒙太奇 `Montage_Play` 不会把已更短的混出时长拉长。

## UE6 Python 与 `CR_Mannequin_Body` 烘焙静态 CAS 注意事项

1. **`SequencerTools.export_anim_sequence` 会静默丢失 `CR_Mannequin_Body` 全部 14 根右手手指骨骼**：在 UE6 中从 `LS` 导出 `CR_Mannequin_Body` 动作到 `UAnimSequence` 时，身体与左手骨骼正确，但全部 14 根 `*_r` 手指骨骼（`index/middle/ring/pinky/thumb`）会被重置回参考姿势。烘焙后务必逐骨比对 `SkeletalMeshComponent.get_socket_transform` 与 `AnimPoseExtensions.get_anim_pose_at_time`；对静态动作可直接按 `b_wt.make_relative(p_wt)` 通过 `anim_seq.controller.set_bone_track_keys(...)` 写入全部骨骼，并**渲染烘焙后的 `AS_`（编辑器预览需调用 `set_update_animation_in_editor(True)` 与 `override_animation_data` 强制求值）**进行视觉复核。
2. **`CR_Mannequin_Body` 手部控件与手指弯曲轴向（实测）**：
   - `hand_r_ik_ctrl` 到 `hand_r` 骨骼映射：`ctrl.x = +bone.x`（指尖），`ctrl.y = +bone.z`（小指侧，`-bone.z` 为拇指），`ctrl.z = -bone.y`（`+bone.y` 为掌心法线）。
   - `hand_l_ik_ctrl` 到 `hand_l` 骨骼映射：`ctrl.x = +bone.x`，`ctrl.y = -bone.z`，`ctrl.z = +bone.y`。
   - 手指朝掌心弯曲符号：右手（`*_r_ctrl`）用**负 `Yaw`**，左手（`*_l_ctrl`）用**正 `Yaw`**。
3. **Python 构造 `FullBody` 槽位 `UAnimMontage`**：UE6 中 `SlotAnimationTrack.slot_name`、`AnimTrack.anim_segments`、`AnimSegment.start_pos` 在 Python 均只读，不能直接赋值；先用 `AnimMontageFactory`（设置 `source_animation`）创建资产，再通过 `st = unreal.SlotAnimationTrack(); st.import_text('(SlotName="FullBody",AnimTrack=(AnimSegments=((CachedPlayLength=...,AnimReference="...",AnimEndTime=...))),bDeferLoading=False)')` 与 `am.set_editor_property("slot_anim_tracks", [st])` 写入，并补齐 `[0, length] -> 1.0` 的 `DisableLegIK` 曲线。
4. **不要清空 `FContextualAnimSceneSection::WarpPointDefinitions` 中的 `SyncPoint`**：从现有 CAS 复制新建时若清空 `warp_point_definitions`，保存触发的 `PreSave() -> PrecomputeData()` 会产出空的 `AlignmentData`；应保留 `WarpTargetName="SyncPoint", Mode=PrimaryActor`，保存后重载资产检查 `AlignmentData` 是否包含 `SyncPoint` 与非空 `PosKeys`/`RotKeys`。
