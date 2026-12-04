# Contextual Animation 参考手册 (UE 5.8)

本手册汇总 UE 5.8 `ContextualAnimation` 插件的数据资产结构、工具库 API、控制台变量及资产编辑器工作流。

---

## 1. 数据资产字段速查

### `UContextualAnimRolesAsset`（`ContextualAnimSceneAsset.h`）
| 字段 | 类型 | 说明 |
|---|---|---|
| `Roles` | `TArray<FContextualAnimRoleDefinition>` | 场景中所有参与角色的定义列表 |

`FContextualAnimRoleDefinition`：
- `Name`（`FName`）：角色名（如 `Attacker`、`Defender`、`Door`）
- `bIsCharacter`（`bool`）：是否为人形角色（影响编辑器预览胶囊体）
- `PreviewCapsuleHalfHeight` / `PreviewCapsuleRadius`：编辑器预览胶囊尺寸
- `MeshToComponent`（`FTransform`）：骨骼网格相对 Actor 根组件的偏移（标准 `ACharacter` 通常为 Z = -88, Yaw = -90）

### `UContextualAnimSceneAsset`（`ContextualAnimSceneAsset.h`）
| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `RolesAsset` | `TObjectPtr<UContextualAnimRolesAsset>` | `nullptr` | 引用的角色定义资产 |
| `PrimaryRole` | `FName` | `NAME_None` | 空间参考基准角色 |
| `Tag` | `FGameplayTag` | 空 | 可选资产标识 Tag |
| `Sections` | `TArray<FContextualAnimSceneSection>` | 空 | 交互阶段数组（如 Intro / Loop / Outro） |
| `Radius` | `float` | `0.f` | 交互作用半径元数据 |
| `CollisionBehaviors` | `TArray<FContextualAnimCollisionBehaviorParams>` | 空 | 碰撞接管策略列表（支持 `IgnoreActorWhenMoving`、`IgnoreChannels`、`CollisionProfile`） |
| `AttachmentParams` | `TArray<FContextualAnimAttachmentParams>` | 空 | 角色附加参数（Role / SocketName / RelativeTransform） |
| `IKTargetParams` | `FContextualAnimIKTargetParams` | — | 按 Role 配置的 IK 目标定义与 `AlphaProvider` |
| `bFindIdealAnimStartTime` | `bool` | `false` | 是否根据实际距离跳过多余接近段 |
| `FindIdealStartTimeMargin` | `float` | `0.2f` | 保留给 Motion Warping 的末尾安全时间余量（秒） |
| `bIgnoreClientMovementErrorChecksAndCorrection` | `bool` | `true` | 交互期间忽略客户端移动纠偏 |
| `bDisableMovementReplicationForSimulatedProxy` | `bool` | `false` | 交互期间关闭 SimulatedProxy（NPC）的移动复制 |
| `bPrecomputeAlignmentTracks` | `bool` | `false` | 是否离线预计算并缓存对齐轨道 |
| `SampleRate` | `int32`（1~60） | `15` | 对齐与 IK 轨道采样帧率 |

### `FContextualAnimSceneSection` / `FContextualAnimSet` / `FContextualAnimTrack`
- **`FContextualAnimSceneSection`**：
  - `Name`（`FName`）、`AnimSets`（`TArray<FContextualAnimSet>`）
  - `WarpPointDefinitions`（`TArray<FContextualAnimWarpPointDefinition>`）
  - `bSyncAnimations`（`bool`，默认 `true`）：是否将非 SyncLeader 的蒙太奇同步跟随 SyncLeader
- **`FContextualAnimSet`**：
  - `Name`（`FName`）、`Tracks`（`TArray<FContextualAnimTrack>`）、`WarpPoints`（`TMap<FName, FTransform>` 离线缓存）、`RandomWeight`（`0.0~1.0`，默认 `1.0`）
- **`FContextualAnimTrack`**：
  - `Animation`（`TObjectPtr<UAnimSequenceBase>`，运行时需为 `UAnimMontage`）
  - `AnimMaxStartTime`（`float`）、`bOptional`（`bool`）
  - `bChangeMovementMode`（默认 `true`）、`MovementMode`（默认 `MOVE_Walking`）、`CustomMovementMode`
  - `bControlCharacterRotation`（默认 `true`）
  - `SelectionCriteria`（`TArray<TObjectPtr<UContextualAnimSelectionCriterion>>`，Instanced）
  - `MeshToScene`（`FTransform`）：在场景编辑器中调整的角色相对场景原点的初始变换
  - `AlignmentData` / `IKTargetData`（`FContextualAnimAlignmentTrackContainer`）

---

## 2. `UContextualAnimSceneActorComponent` 委托与核心 API

### 蓝图可绑定委托
| 委托名 | 签名参数 | 触发时机 |
|---|---|---|
| `OnJoinedSceneDelegate` | `(SceneActorComp)` | 自身完成 `JoinScene` 或 `LateJoinScene` 后 |
| `OnLeftSceneDelegate` | `(SceneActorComp)` | 自身完成 `LeaveScene` 且 `Bindings` 已重置后 |
| `OnPlayMontageNotifyBeginDelegate` | `(SceneActorComp, NotifyName)` | 当前蒙太奇触发 PlayMontageNotifyBegin 时 |
| `OnMontageBlendingOutDelegate` | `(SceneActorComp, BlendingOutMontage, bInterrupted)` | 属于当前场景的蒙太奇（在 `AnimsPlayed` 中）开始 BlendOut 时 |
| `OnMontageReachedEndDelegate` | `(SceneActorComp, Montage, LoopCounter)` | 当前循环蒙太奇到达末尾但未 BlendOut 时 |

### 状态查询 API
- `GetBindings()` → `const FContextualAnimSceneBindings&`
- `IsInActiveScene()` → `bool`
- `IsOwnerLocallyControlled()` → `bool`
- `GetIKTargets()` → `const TArray<FContextualAnimIKTarget>&`
- `GetIKTargetByGoalName(FName GoalName)` → `const FContextualAnimIKTarget&`

---

## 3. `UContextualAnimUtilities` 关键工具函数

| 类别 | 函数 | 用途 |
|---|---|---|
| **绑定创建** | `BP_CreateContextualAnimSceneBindings` / `BP_CreateContextualAnimSceneBindingsForTwoActors` | 蓝图构建 `FContextualAnimSceneBindings` |
| **覆写注入** | `BP_AddContextualAnimationOverrideProvider` | 为 `Bindings` 挂载 `IContextualAnimOverrideInterface` |
| **Warp 计算** | `BP_SceneBindings_CalculateWarpPointsForSectionAtIndex` / `BP_SceneBindings_AddOrUpdateWarpTargetsForSectionAtIndex` | 手动计算并更新指定 Section 的 Warp Targets |
| **组件获取** | `TryGetSkeletalMeshComponent` / `TryGetAnimInstance` / `TryGetActiveAnimMontageInstance` / `TryGetMeshComponentWithSocket` | 安全获取 Actor 的网格/动画实例（兼容 `IContextualAnimActorInterface`） |
| **姿势与根运动** | `ExtractLocalSpacePose` / `ExtractComponentSpacePose` / `ExtractRootMotionFromAnimation` / `ExtractRootTransformFromAnimation` | 离线或运行时提取动画姿势与根运动（在 Tick 外调用需加 `FMemMark`） |
| **轨道生成** | `GenerateAlignmentTrack` / `GenerateIKTargetTrack` / `GenerateAlignmentTracksForBindings` | 动态为覆写动画或绑定重建对齐/IK 轨道 |
| **Warp 窗口查询** | `FindFirstWarpingWindowForWarpTarget` / `GetStartAndEndTimeForWarpSection` | 查询蒙太奇中 Motion Warping Notify 的起止时间与名称 |
| **调试绘制** | `BP_DrawDebugPose` / `DrawPose` / `DrawDebugAnimSet` / `DrawSector` | 绘制指定时刻的角色骨骼姿势或扇形区域 |

---

## 4. 控制台变量（CVars）与调试

| CVar | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `a.ContextualAnim.IK.Debug` | `int32` | `0` | 非 Shipping/Test 构建下设为 `1` 绘制实时 IK 目标坐标系、父骨骼连线及颜色渐变（红→绿表示 Alpha 0→1） |
| `a.ContextualAnim.IK.DrawDebugLifetime` | `float` | `0.0` | IK 调试绘制的持续时间（秒） |
| `a.ContextualAnim.LeaveSceneOnEndPlay` | `bool` | `true` | Actor `EndPlay` 时若仍处于活跃场景中，自动调用 `LeaveScene()` |

### 日志排错技巧

在控制台或 `DefaultEngine.ini` 中开启详细日志，几乎所有绑定失败、条件不通过、IdealStartTime 计算与网络 `OnRep` 过程都有完整输出：

```ini
[Core.Log]
LogContextualAnim=Verbose
```

或运行时控制台输入：
```text
log LogContextualAnim Verbose
```

---

## [DataAsset] 5. 资产编辑器制作检查清单

[DataAsset] 在 UE 编辑器中创建和配置 `UContextualAnimSceneAsset` 时，按以下顺序逐项核对：

1. [DataAsset] **创建 `UContextualAnimRolesAsset`**：定义所有 Role 名称、是否 Character 及 `MeshToComponent` 偏移（Humanoid 角色常见 Z = -88, Yaw = -90）。
2. [DataAsset] **创建 `UContextualAnimSceneAsset`**：关联 `RolesAsset`，指定 `PrimaryRole`，并在 `OverridePreviewData` 配置各 Role 的预览骨骼/静态网格或 Actor 蓝图。
3. [DataAsset] **添加 Section 与 AnimSet**：
   - [DataAsset] 每个 Track 填入 **`UAnimMontage`**（不要填 `UAnimSequence`），确认动画已启用 **Root Motion**。
   - [DataAsset] 在视口中拖动各角色调整 `MeshToScene`，使关键接触帧（Sync Frame）完美对齐。
4. [DataAsset] **配置 Warp Points**：
   - [DataAsset] 在 Section 的 `WarpPointDefinitions` 添加 Warp Point（如 `SyncPoint`），选择 `PrimaryActor` / `Socket` / `Custom`。
   - [DataAsset] 在对应角色的蒙太奇时间轴添加 `UAnimNotifyState_MotionWarping`（RootMotionModifier 常用 `SkewWarp`），其 `WarpTargetName` 必须与 `WarpPointDefinitions` 中的名称完全一致。
5. [DataAsset] **配置 Selection Criteria**：
   - [DataAsset] 在 Secondary（或 Primary）Track 的 `SelectionCriteria` 中添加 `TriggerArea` / `Cone` / `Distance` 或自定义条件，并在编辑器视口中开启可视化检查触发区域。
6. [DataAsset] **配置可选增强**：
   - [DataAsset] **动态 IK**：在 `IKTargetParams` 添加 `GoalName`、`BoneName`、`TargetRoleName`、`TargetBoneName`；在蒙太奇上添加 `UAnimNotifyState_IKWindow`（`GoalName` 匹配），并在角色动画蓝图的 IK Rig 节点中接入组件。
   - [DataAsset] **提前退出**：在蒙太奇收尾段添加 `UAnimNotifyState_EarlyOutContextualAnimWindow`。
   - [DataAsset] **碰撞/移动**：配置 `CollisionBehaviors`（如双人贴身动作添加 `IgnoreActorWhenMoving`），检查每条 Track 的 `MovementMode` 和 `bControlCharacterRotation`。
   - [DataAsset] **多阶段预览**：在 `MultiSectionPreviewSequence` 中编排 `Intro -> Loop xN -> Outro` 预览连贯性。
