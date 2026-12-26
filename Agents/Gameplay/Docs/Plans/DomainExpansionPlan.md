# 领域展开（DomainExpansion）完善设计方案

## 1. 目标与现状索引

目标路径：`/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion/`

### 1.1 已有基础（索引）

- 核心运行时逻辑：[DomainExpansionComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionComponent.h)、[DomainExpansionComponent.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Domain/DomainExpansionComponent.cpp)、[GameplayAbility_DomainExpansion.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/GameplayAbility_DomainExpansion.h)、[DomainExpansionClientComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionClientComponent.h)、[Attribute_JujutsuSorcerer.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Attributes/Attribute_JujutsuSorcerer.h)。
- 已有美术与场景资产：
  - 五条悟「无量空处」天空盒关卡：`/ShinjukuShowdown/Maps/DomainExpansion/L_Domain_UnlimitedVoid`（含 `SM_SkySphere` + `MI_Domain_UnlimitedVoid_Sky` + 透明圆盘地面 `DomainFloor_Transparent` + `DomainEntry_0/1` + 局部 `DomainPostProcess`）。
  - 宿傩「伏魔御厨子」建筑网格：`/ShinjukuShowdown/Environment/DomainExpansion/Sukuna/SM_MalevolentShrine_UE/StaticMeshes/SM_MalevolentShrine`（包围盒约 10.7m × 12.2m × 10.1m，13 套 PBR 材质）。
  - 既有运镜与可斩击建筑契约：`/YanGameCore/Camera/DA_CameraCatalog_Default` 已注册 `Camera.Shot.DomainExpansion` -> `CR_Shot_DomainExpansion`；可斩击建筑统一接口为 [SliceableTargetInterface.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/SliceableTargetInterface.h)；术式熔断组件为 [YanTechniqueComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameAbility/Public/Components/YanTechniqueComponent.h)；Mover 移速锁定为 [MoverMovementLibrary.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameMover/Public/MoverLibrary/MoverMovementLibrary.h)。

### 1.2 已确认缺口

1. **5 个 GA 蓝图默认属性全空**（CL 389 父类修复导致）：`GA_PreDomainExpansion_Gojo/Sukuna`、`GA_DomainExpansion_Gojo/Sukuna`、`GA_DomainAdversarial_GojoSukuna` 的引用均已清空，当前无法触发。
2. **五条悟内景未接入**：`DA_LevelInstance_Gojo.InteriorLevel` 仍指向灰盒 `L_Domain_Gojo`，未切换到 `L_Domain_UnlimitedVoid`；且 `L_Domain_UnlimitedVoid` 缺少外圈防坠落空气墙。
3. **主 Level 外部表现仍是灰盒圆柱**：
   - `L_DomainExterior_Gojo` 缺少从外部观察的**纯黑结界球体**、膨胀/裂纹/碎裂消散演出，以及返程防卡模碰撞控制。
   - `L_DomainExterior_Sukuna` 尚未放入 `SM_MalevolentShrine`（及破土升起演出与范围边界视觉提示）。
4. **缺少领域玩法闭环**：缺少持续消耗 `Domain` 资源的 GE、五条悟无量空处信息过载禁锢、宿傩伏魔御厨子开放范围周期斩击（含联动切割 `ISliceableTargetInterface`）、领域押合胜负与胜者压制阶段、结束后术式熔断/冷却，以及对 AI 目标与单人测试展开的兼容。

---

## 2. 总体架构与状态流转

```mermaid
flowchart TD
    Pre["前摇 GA_PreDomainExpansion<br/>(相机特写 + 震动 + 登记)"] --> Match{"MatchDistance 内<br/>敌方也在前摇？"}
    Match -->|"是"| Clash["触发 GameState 对抗能力<br/>GA_DomainAdversarial_GojoSukuna"]
    Match -->|"否（前摇正常结束）"| FindTarget["搜寻范围内最近敌方<br/>(优先玩家, 兼容 AI, 可选单人展开)"]
    FindTarget --> Single["触发单方领域<br/>Gojo (闭结界) / Sukuna (开放领域)"]

    Single --> Load["Loading<br/>流送 Exterior (全员) + 可选 Interior (参与者)<br/>驱动黑球膨胀 / 神龛升起"]
    Clash --> Load

    Load --> Enter{"存在 InteriorLevel？"}
    Enter -->|"是（无量空处 / 押合）"| Teleport["Entering<br/>黑闪过渡 + 传送至 L_Domain_UnlimitedVoid"]
    Enter -->|"否（宿傩单方开放领域）"| Active["Active<br/>初始化 Domain=100, 挂载持续衰减与受击损耗"]
    Teleport --> Active

    Active --> Mode{"领域类型"}
    Mode -->|"ClosedBarrier (五条悟)"| GojoLoop["敌方信息过载禁锢 + 持续压制"]
    Mode -->|"OpenBarrier (宿傩)"| SukunaLoop["按物理半径实时作用范围内敌方<br/>周期必中斩击 + 切割 SliceableBuilding"]
    Mode -->|"AdversarialClash (押合)"| ClashLoop["双方必中抵消 + 宿傩外侧持续削弱黑球<br/>同步黑球裂纹强度"]

    ClashLoop -->|"某方 Domain 归零"| Winner{"存在唯一胜者且<br/>WinnerDominanceDuration > 0？"}
    Winner -->|"五条悟胜"| GojoDom["Dominance (五条悟)<br/>神龛消散 + 无量空处必中禁锢"]
    Winner -->|"宿傩胜"| SukunaDom["Dominance (宿傩)<br/>黑球碎裂 + 返回主世界承受神龛范围斩击"]
    Winner -->|"同归于尽 / 时长为0"| Returning

    GojoLoop -->|"Domain 归零 / 死亡 / 结束"| Returning["Returning<br/>通知外部视觉碎裂并立刻关闭阻挡碰撞<br/>返程传送 + 术式熔断 + 卸载流送关卡"]
    SukunaLoop -->|"Domain 归零 / 死亡 / 结束"| Returning
    GojoDom -->|"压制结束 / 死亡"| Returning
    SukunaDom -->|"压制结束 / 死亡"| Returning
```

---

## 3. 类与结构体职责设计（C++ 与编辑器边界）

### 3.1 C++ 层（全部逻辑与状态机，无硬编码 ObjectPath）

| 类型 / 文件 | 职责边界 |
|---|---|
| `DomainGameplayTags` (`Public/Domain/DomainGameplayTags.h/.cpp`) | 集中声明领域原生 `FGameplayTag`（保留现有 `Event.ShinjukuShowdown.Domain.Start`、`PreDomainExpansion.*`、`InputTag.ShinjukuShowdown.Domain.*`，新增 `Status.ShinjukuShowdown.Domain.{Active,UnlimitedVoidOverload,MalevolentShrineTarget,Clash,Burnout}`、`Ability.ShinjukuShowdown.Domain`、`GameplayCue.ShinjukuShowdown.Domain.{Open,Shatter,ShrineSlash}`）。 |
| `FDomainRuleConfig` / `FDomainExpansionSettings` / `FDomainExpansionSession` (`Public/Domain/DomainExpansionTypes.h`) | 数据驱动配置结构：`EDomainType`（`ClosedBarrier` / `OpenBarrier` / `AdversarialClash`）、单人/AI 兼容开关、开放领域半径与周期斩击参数（含建筑切割开关与单次上限）、必中禁锢开关、受击折损 `Domain` 系数、押合外侧削弱速率、胜者压制时长与胜者专用目标 GE、熔断标签；以及会话运行时状态（动态范围目标表、Mover 移速锁句柄、各 Slot 独立状态）。 |
| `ADomainExteriorActor` (`Public/Domain/DomainExteriorActor.h/.cpp`) | 轻量外部结界/建筑演出 Actor，统一承载两种表现模式 `EDomainExteriorPresentationMode`：`ExpandSphere`（五条悟黑球：迅速膨胀展开、受击/押合实时驱动材质 `CrackIntensity`、坍塌时**立刻关闭碰撞**并驱动 `DissolveAmount` 碎裂消散）与 `RiseFromGround`（宿傩伏魔御厨子：破土升起、可选地面半径光环显示、结束时沉降消散）。仅通过组件与动态材质参数驱动，不依赖蓝图节点。 |
| `UDomainExpansionComponent` (`Public/Domain/DomainExpansionComponent.h/.cpp`) | GameState 权威协调器：① 扩充前摇与目标搜寻（优先玩家，兼容 AI Pawn，支持无目标单人测试展开）；② 管理 `Loading -> Entering -> Active -> Dominance -> Returning` 全生命周期；③ 监听生命变化折损 `Domain`；④ 驱动宿傩开放领域物理半径实时进出判定、周期斩击伤害与调用 `ISliceableTargetInterface::TrySubmitWorldSlice`；⑤ 驱动五条悟无量空处 `UMoverMovementLibrary::QueueMaxSpeedScale(0.f)` 禁锢与释放；⑥ 驱动押合胜负切换与按 Slot 通知所有观战者/参与者客户端播放外部展开/裂纹/碎裂动画；⑦ 结束时触发 `UYanTechniqueComponent::ScheduleBurnout` 与结束 GE。 |
| `UDomainExpansionClientComponent` (`Public/Domain/DomainExpansionClientComponent.h/.cpp`) | PlayerController 客户端同步通道：除现有流送与返程确认外，新增三个轻量 Client RPC：① `ClientNotifyExteriorPhase(SessionId, Slot, Phase, CrackAlpha)`（同步驱动本地流送出的 `ADomainExteriorActor` 动画与碰撞状态，解决 `ULevelStreamingDynamic` 跨端独立实例化不复制的问题）；② `ClientPlayTransitionFade(bFadeIn, Duration, Color)`（调用 `PlayerCameraManager->StartCameraFade` 实现进入/离开无量空处的黑闪过渡）；③ `ClientSetOverloadLock(bLocked)`（无量空处必中禁锢期间锁定移动与视角输入，退出/销毁必释放）。 |
| `UGameplayAbility_DomainExpansion` / `UGameplayAbility_PreDomainExpansion` (`Public/Domain/GameplayAbility_DomainExpansion.h/.cpp`) | ① `UGameplayAbility_DomainExpansion` 构造期自动注册 `Event.ShinjukuShowdown.Domain.Start` 的 `AbilityTriggers`，防止蓝图资产因重设父类丢失事件触发器；② `UGameplayAbility_PreDomainExpansion` 接入 `UAbilityTask_PlayCameraShot`（默认标签 `Camera.Shot.DomainExpansion`）并透传单人展开策略。 |

### 3.2 编辑器资产与关卡配置层（纯 Data / Material / Map，零蓝图节点逻辑）

1. **材质资产**：
   - `/ShinjukuShowdown/Environment/DomainExpansion/Gojo/M_Domain_GojoBarrier` 与 `MI_Domain_GojoBarrier`：主 Level 外部黑球材质（Masked 混合模式，极暗黑曜石底色 + 微弱深青紫 Fresnel 边缘反光 + 流动噪声 + `CrackIntensity` 裂纹自发光 + `DissolveAmount` 碎裂溶解裁剪）。
   - `/ShinjukuShowdown/Environment/DomainExpansion/Sukuna/M_Domain_ShrineBoundaryRing` 与 `MI_Domain_ShrineBoundaryRing`：开放领域地面暗红咒力范围环（Translucent Unlit，清晰指示 25m 斩击半径，无碰撞）。
2. **领域关卡**：
   - `L_DomainExterior_Gojo`：移除灰盒扁圆柱，放置 `ADomainExteriorActor`（`ExpandSphere` 模式、球体半径 12m、使用 `MI_Domain_GojoBarrier`、球心高度适配街道站位，坍塌时自动关闭碰撞确保 `DomainReturn_0/1` 安全返回）。
   - `L_DomainExterior_Sukuna`：移除灰盒扁圆柱，放置 `ADomainExteriorActor`（`RiseFromGround` 模式、网格为 `SM_MalevolentShrine`、位于施术者正后方约 9.5m 朝向正前方避免与宿傩重叠卡模，并附带 `MI_Domain_ShrineBoundaryRing` 地面半径环）；调整 `DomainReturn_0/1` 位于神龛前方开阔处。
   - `L_Domain_UnlimitedVoid`：保留现有天空盒、透明圆盘地面与入口点，补齐外圈不可见圆柱形空气墙（半径 ~90m、高 40m、`bHiddenInGame=true`、`BlockAll`），防止角色在透明圆盘边缘跌出天空盒。
3. **DataAsset / GameplayEffect / GA 默认值**：
   - `DA_LevelInstance_Gojo`：`InteriorLevel` 改为 `L_Domain_UnlimitedVoid`。
   - 新增纯数据 GE（`GE_Domain_Drain`、`GE_Domain_Clash`、`GE_Domain_Burnout`、`GE_Domain_UnlimitedVoid_Overload`、`GE_Domain_MalevolentShrine_Target`、`GE_Domain_MalevolentShrine_SlashDamage`）。
   - 完整恢复并校验 5 个 GA 蓝图默认属性：`GA_PreDomainExpansion_Gojo`、`GA_PreDomainExpansion_Sukuna`、`GA_DomainExpansion_Gojo`、`GA_DomainExpansion_Sukuna`、`GA_DomainAdversarial_GojoSukuna`。
   - 保持现有 3 个独立测试 Experience（`Experience_Domain_Gojo`、`Experience_Domain_Sukuna`、`Experience_Domain_GojoSukuna`）可独立测试。

---

## 4. 关键边界与风险控制

1. **黑球外侧阻挡 vs 返程防卡模**：黑球激活期间对外部玩家保持阻挡碰撞（主 Level 外部无法直接穿入）；进入 `Returning` 或黑球破碎时，服务端与所有客户端同步调用 `ADomainExteriorActor::BeginCollapse()`，**第一帧立即置 `NoCollision`** 并开始溶解动画，彻底避免 `ReturnPawn` 阶段被黑球碰撞推飞或卡死。
2. **动态流送 Actor 跨端同步**：`ULevelStreamingDynamic` 在服务器与各客户端加载独立关卡实例，内部静态摆放的 `ADomainExteriorActor` 不具备网络复制通道。因此统一由 `UDomainExpansionComponent` 按 `SessionId + Slot` 通过 `UDomainExpansionClientComponent::ClientNotifyExteriorPhase` 广播阶段与裂纹参数，确保参与者与主世界观战者看到一致的膨胀、开裂与碎裂表现。
3. **无量空处禁锢与 ChaosMover 网络物理兼容**：禁止直接修改移动速度或逐帧覆写位置；统一走 `UMoverMovementLibrary::QueueMaxSpeedScale(Mover, 0.f)` 并保存 `FMovementModifierHandle`，同时向受害者玩家端下发 `ClientSetOverloadLock(true)`，在 `StartReturn` / `EndPlay` / 死亡路径必取消句柄与输入锁。
4. **押合中宿傩胜出时的跨空间切换**：当押合中五条悟 `Domain` 先归零，服务端将 Slot 0（黑球）置为碎裂坍塌，先将双方安全送回主世界（保留 Slot 1 伏魔御厨子继续存在），落地确认后再进入 `Dominance` 阶段对五条悟执行伏魔御厨子范围斩击；避免在角色仍在高空 `L_Domain_UnlimitedVoid` 时于主世界空挥斩击。
5. **代码与资产引用规范**：不向 `YanGameCore` 增加任何指向 `ShinjukuShowdown` 的反向引用，直接复用 `YanGameCore` 已注册的 `Camera.Shot.DomainExpansion` 与 `UYanTechniqueComponent`；所有新资产在完成后使用 `AssetToolset.ValidateAssets` 校验无违规引用。

---

## 5. TDD 与验证计划

1. **红灯先行（C++ 自动化测试）**：在 `DomainExpansionTest.cpp` 补充以下测试并先验证设计契约，再完成实现使全部测试通过：
   - `YanGame.Domain.PreparationBoundaries`（既有测试保持通过）
   - `YanGame.Domain.ComponentRemovalReturnsPlayers`（既有测试保持通过）
   - `YanGame.Domain.ResourceLifecycle`（既有测试保持通过）
   - `YanGame.Domain.SoloAndAITargetAcquisition`（单人无目标展开、AI 目标拉入与玩家优先级）
   - `YanGame.Domain.OpenDomainRadiusAndBuildingSlice`（伏魔御厨子物理半径进出动态 GE、周期斩击伤害、调用 `ISliceableTargetInterface::TrySubmitWorldSlice` 切割建筑）
   - `YanGame.Domain.AdversarialClashAndDominance`（受击损耗 `Domain`、外侧削弱、押合胜负切换 `Dominance` 与结束熔断清理）
   - `YanGame.Domain.ExteriorActorLifecycle`（黑球膨胀/裂纹/碎裂与坍塌立即关闭碰撞、神龛升起/沉降状态机）
2. **编译与编辑器验证**：
   - 使用 `Build.bat YanGameEditor Win64 Development`（或关闭编辑器后重新编译并启动，视编辑器状态而定）编译校验零警告/零错误。
   - 运行上述全部 `YanGame.Domain.*` 自动化测试。
   - 使用 Unreal MCP 重新读取所有修改过的 GA/GE/DA/Level 属性、运行 `AssetToolset.ValidateAssets`，并截图核查 `L_DomainExterior_Gojo`（黑球外观）、`L_DomainExterior_Sukuna`（神龛朝向与范围环）与 `L_Domain_UnlimitedVoid`（空气墙与视野）。
3. **PIE 实测交由用户验收**（遵循团队规则，不擅自执行 PIE 测试，交付时附清晰的双人/单人测试步骤清单）。
