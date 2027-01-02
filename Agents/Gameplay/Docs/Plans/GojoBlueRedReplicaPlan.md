# GojoBlue / GojoRed 复刻 CrossingAbyss 技能方案

## 1. 目标与边界

参考 `/ColorTransfer/Experiences/ExperienceDefinitions/Experience_CrossingAbyss` 中的蓝/红核心右键蓄力技能，在 `ShinjukuShowdown` 中零依赖 `ColorTransfer` 完整复刻，并直接替换：
- `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoBlue/Experience_GojoBlue`
- `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoRed/Experience_GojoRed`

不复刻 `ColorTransfer` 专属的颜料注入（`ColorPigmentSet` / `ColorPigmentRulesComponent` / `GA_ColorShot` / `GA_ColorInteract` / `GA_ColorPurple` / `ColorFusionOrb`）。

---

## 2. 现有基础与差距核对

1. **已共享在 `YanGameCore` 的底层抽象（直接复用，禁止重复造轮子）**：
   - `UAbility_Charge`（`YanGameAbility`）：右键按住蓄力、手部挂球、6 档定时刷新、松手触发 `OnChargeReleased`。
   - `UOrbChargeComponent`（`YanGameAbility`）：蓄力进度/档位复制、缩放插值、档位音效。
   - `UAbility_AttractOrb`（`YanGameMover`）：蓄力球脱手后交由服务器操控并按蓄力时长设置生命周期，球销毁即结束技能。
   - `AMoverAttractionActor`（`YanGameMover`）：径向牵引刷新（`RefreshRadialAttraction`）+ 视角操控（鼠标左键推远、鼠标右键拉近、左 Ctrl 取消并销毁）。
   - `ActionSet_Core`（`YanGameCore`）：已通过 `IMC_Base` + `InputConfig_Base` 绑定鼠标右键 → `InputTag.Mouse.Right`。
   - `PawnData_Gojo` → `B_DefaultPawn_Shinju` → `MoverSet_Gojo`：已配置 `ChaosAttractionMode` 与 `ChaosAttractionEnterCheck`，胶囊体使用 `YanPawnCapsule`（对 `Weapon_Capsule / ECC_GameTraceChannel3` 为 `Block`），网格使用 `SKM_Manny` + `ABP_Mannequin_Base`。
2. **必须补齐的关键差距**：
   - `/YanGameCore/Characters/UE5_Mannequins/Meshes/SK_Mannequin` 缺少 `finger_r` 插槽（`YanShooterContent` 骨架上挂在 `middle_03_r`，偏移 `(-11, -1, 0)`），需补加以确保红球挂点与 `CrossingAbyss` 完全一致。
   - 蓝/红蓄力动画、球体材质、引爆紫爆 Niagara 特效需独立复制到 `ShinjukuShowdown` 内并断绝指向 `/ColorTransfer/` 的引用。

---

## 3. C++ 类职责设计（`ShinjukuShowdownRuntime`）

| 类名 | 基类 | 职责 |
|---|---|---|
| `AGojoChargeOrb` | `AMoverAttractionActor` | 蓄力球基类。持有无碰撞 `UStaticMeshComponent`（`OrbMesh`）与 `UOrbChargeComponent`；提供 `AuthSetCharge`、`GetChargeAlpha` 及 `AuthFlyTo`（支持固定目标点或实时追踪目标组件插槽，到达触发 `OnArrived` 或自毁）。 |
| `AGojoAttractOrb` | `AGojoChargeOrb` | 苍（蓝方吸引球）。`BeginPlay` 在服务器启动 `StartAttraction()`、非专服预加载引爆特效/音效；`GetAttractRadius_Implementation` 按蓄力进度插值 `AttractRadiusRange`；`AuthDetonate(Location)` 经 `NetMulticast` 播放爆炸 VFX/SFX 并销毁自身。 |
| `UGameplayAbility_GojoBlue` | `UAbility_AttractOrb` | 苍技能。复刻 `UAbility_BlueAttractOrb`（去掉颜料准入与左键射线屏蔽标签），构造函数设置 `OrbSocket = "weapon_r"`、`OrbClass = AGojoAttractOrb::StaticClass()`；蓄力、脱手操控、销毁结束全走 `UAbility_AttractOrb`。 |
| `UGameplayAbility_GojoRed` | `UAbility_Charge` | 赫技能。复刻 `UAbility_RedBlinkShot`（去掉颜料注入与融合球通知）：`OrbSocket = "finger_r"`；松手时本地控制端沿相机中心做 `ECC_GameTraceChannel3` 射线检测 + `TraceAttractOrbs`（对场上 `AGojoAttractOrb` 包围球求交），通过 GAS `TargetData` 上传服务器；服务器按服务器计时冻结档位截断射程：命中 `AGojoAttractOrb` 则追踪飞抵并 `AuthDetonate`；命中 `APawn` 则追踪飞抵 `spine_05`，调用 `UMoverAuthorityLibrary::ApplyChaosVelocity`（覆盖速度）与 `ApplyNoLanding`，附着停留 `OrbLingerTime` 后自毁；未命中则飞向终点自毁。 |

- **GameplayTag 规范**：使用 `ShinjukuShowdown` 命名空间标签 `Ability.ShinjukuShowdown.GojoBlue`、`Ability.ShinjukuShowdown.GojoRed`（并在 `ActivationOwnedTags` 保留 `Event.Movement.WeaponFire` 以驱动 `ABP_Mannequin_Base` 持握朝向）。

---

## 4. 编辑器资产配置（零引用 `/ColorTransfer/`）

### 4.1 独立复制的美术/动画资产
| 源资产（参考，不引用） | 目标路径（`ShinjukuShowdown`） | 关键检查项 |
|---|---|---|
| `M_CT_Solid` / `MI_CT_Solid_Blue` / `MI_CT_Solid_Red` | `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoBlue/Materials/M_GojoOrb_Solid`、`MI_GojoOrb_Blue`、`/GojoRed/Materials/MI_GojoOrb_Red` | 材质实例 Parent 改为本地 `M_GojoOrb_Solid`，参数值与源资产一致 |
| `MI_CT_Flipbook_Pyro_Purple`、`NS_CT_PurpleExplosion` | `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoBlue/Effects/MI_GojoPurpleExplosion_Pyro`、`NS_GojoPurpleExplosion` | Niagara 内材质引用替换为本地 `MI_GojoPurpleExplosion_Pyro`；爆炸音效复用公共 `/YanShooterContent/Audio/Sounds/Explosions/MSS_Explosions_Grenade` |
| `SK_Mannequin_Sequence_Blue` + `Montage` | `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoBlue/Animations/AS_GojoBlue_Charge`、`AM_GojoBlue_Charge` | Montage 的 `SlotAnimTracks` 引用指向本地 `AS_GojoBlue_Charge`，保留 `UpperBody` Slot |
| `SK_Mannequin_Sequence_Red` + `Montage` | `/ShinjukuShowdown/Experiences/ExperienceDefinitions/GojoRed/Animations/AS_GojoRed_Charge`、`AM_GojoRed_Charge` | Montage 的 `SlotAnimTracks` 引用指向本地 `AS_GojoRed_Charge`，保留 `UpperBody` Slot |

### 4.2 蓝图与数据资产参数对照
- **`B_GojoAttractOrb`**（`GojoBlue/`，父类 `AGojoAttractOrb`）：
  - `OrbMesh`: `/Engine/BasicShapes/Sphere`，材质 `MI_GojoOrb_Blue`
  - `ScaleRange=(0.2, 0.8)`、`AttractRadiusRange=(100, 500)`、`InnerRadius=100`、`PullSpeed=1000`、`AttractionRefreshInterval=0.016`、`MoveSpeed=1000`、`PushSpeed=1000`、`AimDistanceRange=(100, 50000)`、`FlySpeed=4000`
  - `DetonateEffect=NS_GojoPurpleExplosion`、`DetonateSound=MSS_Explosions_Grenade`
- **`GA_GojoBlue`**（`GojoBlue/`，父类 `UGameplayAbility_GojoBlue`）：
  - `ControlDurationByCharge=(3, 20)`、`MaxChargeTime=5`、`ChargeTierCount=6`、`OrbSocket=weapon_r`、`OrbClass=B_GojoAttractOrb`、`ChargeMontage=AM_GojoBlue_Charge`、`ActivationOwnedTags=Event.Movement.WeaponFire`
- **`B_GojoChargeOrb_Red`**（`GojoRed/`，父类 `AGojoChargeOrb`）：
  - `OrbMesh`: `/Engine/BasicShapes/Sphere`，材质 `MI_GojoOrb_Red`、`ScaleRange=(0.1, 0.1)`、`FlySpeed=4000`
- **`GA_GojoRed`**（`GojoRed/`，父类 `UGameplayAbility_GojoRed`）：
  - `RangeByCharge=(1000, 6000)`、`LaunchSpeedByCharge=(1000, 2000)`、`LaunchUpSpeed=1000`、`NoLandingDuration=0.3`、`OrbLingerTime=0.3`、`HitAttachSocket=spine_05`、`MaxChargeTime=5`、`ChargeTierCount=6`、`OrbSocket=finger_r`、`OrbClass=B_GojoChargeOrb_Red`、`ChargeMontage=AM_GojoRed_Charge`、`ActivationOwnedTags=Event.Movement.WeaponFire`
- **`Experience_GojoBlue` & `Experience_GojoRed` 替换**：
  - 保留 `GameFeaturesToEnable=["ShinjukuShowdown"]`、`DefaultPawnData=PawnData_Gojo`、`ActionSets=[ActionSet_Core, ActionSet_CoreHUD]`、`W_GameCrosshair`；
  - `GameFeatureAction_AddAbilities` 分别授予 `AbilitySet_GojoBlue`（`GA_GojoBlue` → `InputTag.Mouse.Right`）和 `AbilitySet_GojoRed`（`GA_GojoRed` → `InputTag.Mouse.Right`）；
  - 移除原 `IMC_Gojo`/`InputConfig_Gojo` 与 `IMC_Red`/`InputConfig_Red`（`E/Q` 旧键位），完全复用 `ActionSet_Core` 的鼠标右键触发及 `AMoverAttractionActor` 的左键推/右键拉/左 Ctrl 取消操作。

---

## 5. 验证计划

1. 编写 `ShinjukuShowdownRuntime` 自动化测试，覆盖 `AGojoChargeOrb` 缩放/飞行追踪、`AGojoAttractOrb` 蓄力半径插值与引爆、`UGameplayAbility_GojoRed` 射程与击飞档位插值及 `TraceAttractOrbs` 球体求交逻辑。
2. `YanGameEditor Win64 Development` 编译通过并运行新增自动化测试。
3. 对所有新增及修改的资产运行 `GetDependencies` 与 `ValidateAssets`，确认零引用 `/ColorTransfer/` 且无验证错误；PIE 测试交由用户执行。
