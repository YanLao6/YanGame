# 五条悟常驻领域（双关卡联机无缝进出）设计方案

## 1. 目标与现状索引

- 关联 Experience：`/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion/Gojo/Experience_Domain_Gojo`
- 复用双关卡定义：`/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion/Gojo/DA_LevelInstance_Gojo`
  - 外景关卡：`/ShinjukuShowdown/Maps/DomainExpansion/L_DomainExterior_Gojo`（黑球，半径 `1200cm`，球心局部高度 `750cm`）
  - 内景关卡：`/ShinjukuShowdown/Maps/DomainExpansion/L_Domain_UnlimitedVoid`（天空球半径 `40960cm`，圆盘地面半径 `9750cm`，空气墙内缘 `8900cm`）
- 已有底层能力索引：
  - 领域协调与返程安全落点：[DomainExpansionComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionComponent.h)、[DomainExpansionTransition.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Domain/DomainExpansionTransition.cpp)
  - 外部结界表现：[DomainExteriorActor.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExteriorActor.h)
  - 本地黑影滤镜修饰器：[DomainShadowFilterCameraModifier.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainShadowFilterCameraModifier.h)
  - ChaosMover 联机权威传送：[MoverAuthorityLibrary.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameMover/Public/MoverLibrary/MoverAuthorityLibrary.h)、[YanTeleportEffect.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameMover/Public/MoverEffect/YanTeleportEffect.h)
  - 托管相机系统：[GameplayCameraManager.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameplay/Public/Camera/GameplayCameraManager.h)

核心目标：新建联机可玩的测试关卡 `/ShinjukuShowdown/Maps/DomainExpansion/L_Domain_Gojo_Persistent`（使用 `Experience_Domain_Gojo`），内置一个已展开且常驻存在的五条悟领域：外观为 `12m` 半径无碰撞黑球，内部为 `80m` 活动半径的 `L_Domain_UnlimitedVoid` 世界，任意多名联机玩家可自由、丝滑地进出且内外互不干扰。

---

## 2. 核心架构与联机数据流

```mermaid
flowchart LR
    subgraph PersistentLevel["L_Domain_Gojo_Persistent (同一个联机 UWorld)"]
        Main["主世界区域 (Z=0)<br/>常驻外景 L_DomainExterior_Gojo<br/>无碰撞黑球 R_out = 12m"]
        Interior["高空隔离区 (Z=100000)<br/>常驻内景 L_Domain_UnlimitedVoid<br/>活动边界 R_in = 80m"]
        Portal["APersistentDomainActor<br/>(Replicated, AlwaysRelevant)"]
    end

    Main -->|"3D 球面穿入 (r <= R_enter)<br/>保持朝向与动量"| Interior
    Interior -->|"水平越界 (r_2d >= R_exit)<br/>按高度截面反算外球表面"| Main
    Portal -->|"双端同步预流送两个 Level<br/>外球置 Active + NoCollision"| Main
    Portal -->|"Authority Teleport (保留速度)<br/>+ 同步成员集合 & 相关性"| Interior
    Portal -->|"本地 ViewTarget 跨界检测<br/>CameraCut + 光照隔离 + 短促黑膜过渡"| Main
```

---

## 3. C++ 与编辑器边界设计

### 3.1 C++ 层（全部逻辑、几何计算、网络同步与本地渲染隔离，零硬编码 ObjectPath）

| 类型 / 文件 | 职责边界 |
|---|---|
| `APersistentDomainActor` (`Public/Domain/PersistentDomainActor.h` / `Private/Domain/PersistentDomainActor.cpp`) | 放置于主关卡的常驻领域协调 Actor（`bReplicates = true`、`bAlwaysRelevant = true`）：<br/>1. **常驻双关卡流送**：在服务端与所有客户端的 `BeginPlay` 通过 `ULevelStreamingDynamic` 同步预加载 `LevelDefinition->ExteriorLevel`（本地位置）与 `LevelDefinition->InteriorLevel`（`InteriorWorldOffset`）；外景可见后将 `ADomainExteriorActor` 强制置为 `Active` 且 `NoCollision`；内景可见后解析 `ADomainEntryPoint` 锚点并缓存内景灯光。<br/>2. **非欧几里得球面映射纯函数**：<br/>   - `ComputeExteriorToInteriorTransform`：以 3D 球心判定穿入，保持水平方位向量 $\hat{n}$、相对地面高度 $\Delta z$ 与水平朝向，落点位于内景边界内侧 `InteriorExitRadiusCm - InteriorEntryInsetCm`。<br/>   - `ComputeInteriorToExteriorTransform`：内景水平越过 `InteriorExitRadiusCm` 时，按当前高度反算外球该高度切片半径 $r_{\text{slice}} = \sqrt{\max(0, R_{\text{out}}^2 - (Z - Z_{\text{center}})^2)}$，将玩家平滑送至外球表面外侧 `r_slice + ExteriorExitOffsetCm`，并经扫掠防穿墙 + 贴地校验避免卡模。<br/>3. **联机无缝传送与防抖**：服务端轮询场景内所有存活 Pawn，按迟滞带 + 单 Pawn 冷却（默认 `0.35s`）触发传送；优先经 `UMoverAuthorityLibrary::ApplyTeleport(..., bOverrideVelocity=false, ..., bScheduleForSync=true)` 执行 ChaosMover 同步帧传送（保留跑动/冲刺/跳跃速度，不锁输入、不强改视角），无 `UNetworkPhysicsComponent` 时回退 `FYanTeleportEffect` / `TeleportTo`。<br/>4. **多人隔离与相关性**：复制 `TArray<TObjectPtr<APawn>> InteriorOccupants` 标识当前位于领域内的玩家；进入时临时提升 `bAlwaysRelevant` 保证新进玩家首帧零延迟看见内部他人，退出时还原；提供 `ContainsOccupant` / `FindSpaceIdForActor` 供 `UDomainExpansionComponent::CanInteract` 联动隔离跨空间伤害与 GE。<br/>5. **本地丝滑过渡（零 RPC 时序错位）**：客户端与 ListenServer 本地每帧检测当前 `ViewTarget` 所在空间是否跳变，跳变同帧立即：① 触发 `PlayerCameraManager->SetGameCameraCutThisFrame()` 及托管相机 `TeleportPhysics` 防跨千米飞跃；② 按本地空间切换主世界光照/天空大气/雾与内景灯光的本地渲染可见性（实现 A 在外、B 在内互不串光）；③ 复用 `UDomainShadowFilterCameraModifier` 播放极短促（~0.25s）的黑膜穿行暗角过渡。 |
| `UDomainExpansionComponent` (`Private/Domain/DomainExpansionComponent.cpp`) | 在 `CanInteract(Source, Target)` 中补充查询 `APersistentDomainActor` 所在空间 ID，使常驻领域内外的角色自动受现有 `GameplayEffectApplicationQueries` 保护，无法跨界误伤。 |

### 3.2 编辑器资产与关卡配置层（纯 Data / Map，零蓝图节点逻辑）

- 新建测试关卡：`/ShinjukuShowdown/Maps/DomainExpansion/L_Domain_Gojo_Persistent`（非 World Partition 常规关卡，杜绝主世界返程流送卸载风险）：
  - `YanWorldSettings`：`DefaultGameplayExperience = Experience_Domain_Gojo`，`bEnableGameplayExperience = true`。
  - 主世界基础环境：`Floor_Main`（100m × 100m 平坦场地，顶面 `Z = 0`）、`DirectionalLight_Sun`、`SkyLight`、`SkyAtmosphere`、`ExponentialHeightFog`、若干外围尺度参照柱。
  - 出生点：多个 `PlayerStart` 布置在黑球外侧 `18m ~ 22m` 处且面向球心，支持单人/双人/多人联机进图直面黑球。
  - 常驻领域实例：`APersistentDomainActor`（`PersistentDomain_Gojo`，坐标 `(0, 0, 0)`）：
    - `LevelDefinition = /ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion/Gojo/DA_LevelInstance_Gojo`
    - `ExteriorSphereLocalOffset = (0, 0, 750)`、`ExteriorSphereRadiusCm = 1200`、`ExteriorTriggerInsetCm = 30`、`ExteriorExitOffsetCm = 160`
    - `InteriorWorldOffset = (0, 0, 100000)`、`InteriorExitRadiusCm = 8000`、`InteriorEntryInsetCm = 450`
    - `TransitionFilterMaterial = /ShinjukuShowdown/Environment/DomainExpansion/Gojo/VFX/MI_PP_Domain_GojoShadowFilter`
    - 编辑器下使用非碰撞参考指示组件标识黑球位置（游戏内自动隐藏，由常驻流送出的真实 `L_DomainExterior_Gojo` 呈现黑球）。

---

## 4. 关键边界与风险控制

1. **球体与地面相交截面偏差**：`L_DomainExterior_Gojo` 球心在 `Z = 750cm`、半径 `1200cm`，地面 `Z = 90cm` 处真实球壳水平半径约 `1002cm`。外球判定统一采用 3D 球心距离、退出按高度反算水平截面半径，确保地面步行与空中跃入都在真正触碰黑球表面时触发。
2. **不破坏现有技能展开**：严禁修改 `L_DomainExterior_Gojo` 或 `L_Domain_UnlimitedVoid` 原始资产的碰撞和结构；黑球 `NoCollision` 仅由 `APersistentDomainActor` 对自身流送实例在运行时覆写，内景 `80m` 退出半径位于 `89m` 空气墙内侧，原技能与常驻领域完全兼容共用。
3. **联机多端光照零串扰**：光照/大气/雾切换仅修改本地组件渲染可见性，绝不经网络复制，保证不同空间玩家各自呈现对应世界光照。
4. **防乒乓震荡**：外部触发半径 < 外部退出落点半径，内部进入落点半径 < 内部退出触发半径，叠加单 Pawn `0.35s` 冷却时间。

---

## 5. TDD 与验证计划

1. **自动化单元测试（先红后绿）**：在 `PersistentDomainTest.cpp` 中覆盖：
   - `YanGame.Domain.PersistentSphereMapping`（3D 球面穿入/按高度切片反算穿出、方向/高度/朝向保持）
   - `YanGame.Domain.PersistentEnterExitAndCooldown`（无碰撞黑球运行时覆写、往返进出状态迁移、迟滞带与冷却防震荡）
   - `YanGame.Domain.PersistentSpaceIsolationAndLighting`（多 Pawn 同场内外 `CanInteract` 隔离、`bAlwaysRelevant` 临时提升与恢复、双世界本地灯光可见性切换）
2. **编译与资产验证**：
   - `Build.bat YanGameEditor Win64 Development` 零错误编译；
   - 运行 `YanGame.Domain.*` 全部自动化测试通过；
   - Unreal MCP 复读 `L_Domain_Gojo_Persistent` 所有关键属性、执行 `AssetToolset.ValidateAssets` 与视口截图核验。
3. **PIE 联机验收**：遵循团队规范交由用户执行，附明确的单人/双人联机验收步骤。
