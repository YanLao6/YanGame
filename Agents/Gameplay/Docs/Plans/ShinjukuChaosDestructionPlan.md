# `L_Shinjuku_Tochomae` 全面切换 UE Chaos 破坏架构方案

## 1. 目标与核心原则

将 `SukunaSlash` 体系从 `FDynamicMesh3` 实时平滑切割全面切换至 **UE 原生 Chaos 破坏系统（`UGeometryCollection` + `UFieldSystemComponent` + 结构锚定）**，在 `/ShinjukuShowdown/Maps/L_Shinjuku_Tochomae` 中永久替换为常驻 `AChaosDestructibleActor`，达成以下目标：

1. **锋利窄切缝，切墙不倒楼**：通过定向薄盒 Chaos 物理场（厚度 `35~60 cm`）仅击碎刀线窄带内的混凝土/玻璃碎块并沿切向喷出，在 60 m 围墙、柱体、摩天楼外墙上直接轰出**真实 3D 立体切缝**；外围/底部通过结构锚定保持稳固，只有完整截断承重截面（如斩断整根柱子）或由特殊大招解锁锚点时才触发脱离倾倒。
2. **全图常驻常开且低闲置开销**：所有替换的 `AChaosDestructibleActor` 启用 **World Partition 空间流送（`bIsSpatiallyLoaded = true`）**、**Nanite `RootProxyMesh`**（未破碎前零额外渲染成本）、**初始休眠 + `bEnableDamageFromCollision = false`**（零无谓物理求解与碰撞误碎）、以及 **`NetDormancy = DORM_Initial`**（未受击零网络带宽，命中瞬间唤醒走 Chaos 原生复制）。
3. **纯 C++ 逻辑 + 数据驱动**：严格遵循项目规范，零蓝图节点逻辑、零硬编码资产路径；所有断裂强度、刀缝厚度、冲量、斩痕贴花材质收口至 `UChaosDestructionProfile` DataAsset。
4. **复用 `ISliceableTargetInterface`**：让宿傩普通斩击（`UGameplayAbility_SukunaSlash`）、伏魔御厨子领域展开（`UDomainExpansionComponent`）与按墙摩擦（`WallDrag`）共享同一套 Chaos 场景。

---

## 2. 架构清理与核心 C++ 类职责

### 2.1 移除的旧 `FDynamicMesh3` 模块与文件
* 删除文件：`MeshSliceSolver.{h,cpp}`、`SliceableBuildingActor.{h,cpp}`、`SliceableBuildingPieceActor.{h,cpp}`、`SliceableBuildingProfile.h`、`SliceableWorldDestructionManager.{h,cpp}`、`SliceableWorldProfile.{h,cpp}`。
* [ShinjukuShowdownRuntime.Build.cs](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/ShinjukuShowdownRuntime.Build.cs)：移除 `GeometryCore`、`GeometryFramework`、`DynamicMesh`、`GeometryAlgorithms`；新增 `FieldSystemEngine`、`ChaosSolverEngine`（保留 `GeometryCollectionEngine`）。
* 清理旧测试资产：`BP_SliceableBuilding_*`、`DA_SliceableBuildingProfile_*`、`DA_SliceableWorldProfile_Tochomae`（避免删除基类后蓝图断链）。

### 2.2 保留与新增的核心 C++ 抽象（`Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/.../SukunaSlash/`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `EChaosDestructibleAnchorMode` | `UENUM` | 结构锚定策略：`None`（自由小物件）、`BottomBase`（底部锚定：柱/亭/花坛/路障/树木/摩天楼 1-2F 底座）、`PerimeterFrame`（底+左右+顶四边锚定：60 m 围墙、24 m 天桥，支持中间切缝不倒）、`SkyscraperFloorBand`（摩天楼单层外围锚定，普通斩击只开外墙 3D 缝，仅特殊技能可解锁上层锚点引发全塔崩塌）。 |
| `FWorldBoundedSlash` | `USTRUCT` | 世界空间有界斩击描述（原点、切面法线、推进方向、半宽、深度、刀缝厚度、ExternalStrain、前向/分离冲量、蓄力进度、`bCanCollapseSkyscrapers`），同时服务 `UGameplayAbility_SukunaSlash` 与 `UDomainExpansionComponent`。 |
| `FSlashScarEventRecord` / `FSlashScarLog` | `FFastArraySerializer` | 地面/道路/桥梁等静态不可破坏表面的同步斩痕日志（支持晚加入重放）。 |
| `UChaosDestructionProfile` | `UPrimaryDataAsset` | 全局数据资产：窄缝厚度（默认 `45 cm`）、蓄力对应的最小/最大 ExternalStrain、前向/外溅碎块初速度、特殊技能断楼 Strain 倍率、静态表面斩痕 Decal 材质与池化上限。 |
| `AChaosDestructibleActor` | `AGeometryCollectionActor` + `ISliceableTargetInterface` | 关卡常驻 Chaos 破坏体基类：统一配置 `ECC_Destructible`、`bEnableReplication = true`、`ReplicationAbandonAfterLevel = 1`、`NetDormancy = DORM_Initial`、空间相关性；`BeginPlay` 按 `AnchorMode` 自动调用 `SetAnchoredByTransformedBox` 完成结构锚定（无需手工摆 `B_AnchorField`）；提供 `ReleaseAnchorsAbovePlane` 供特殊断楼技能调用；实现 `ISliceableTargetInterface::TrySubmitWorldSlice` 直接驱动 Chaos 物理场。 |
| `UChaosSlashDestructionSubsystem` | `UWorldSubsystem` | 纯 C++ Chaos 物理场调度器：持有复用的 `UFieldSystemComponent` 与 `UBoxFalloff` / `UUniformVector` / `UCullingField` 节点；按有界刀面构造定向薄盒（`X = Depth`、`Y = Width`、`Z = BladeThickness`），先唤醒命中目标 `FlushNetDormancy()`，再顺序发射 `Field_ExternalClusterStrain`（仅击碎刀线窄带）与同盒裁剪的 `Field_LinearVelocity`（沿切向与外侧溅出碎块，立刻显现清晰 3D 墙缝）。 |
| `ASlashScarManager` | `AActor` | 关卡唯一轻量同步管理器（`bIsSpatiallyLoaded = false`）：仅负责静态地表/道路/桥梁的池化斩痕 Decal（采用已验证的 UE6 `FRotationMatrix::MakeFromXZ` + `DecalSize(HalfDepth, HalfWidth, HalfLength)` 映射与 `M_SukunaSlash_ScarDecal`）。 |
| `UGameplayAbility_SukunaSlash` | `UYanGameplayAbility` | 保留现有输入、蓄力、视角采样、预览框、Pawn 伤害与 GameplayCue 手感；扇区射线命中 `AChaosDestructibleActor` 或任意 `UGeometryCollectionComponent` 时收集有界刀面并提交 `UChaosSlashDestructionSubsystem::ApplySlashField`（轻小破坏体允许刀面深度内穿透连斩）；命中静态地面/道路则聚合提交 `ASlashScarManager::RecordSurfaceScar`。 |

---

## 3. 新宿全图 Chaos 资产（`GC_*`）与关卡永久替换方案

### 3.1 通过 UE6 Dataflow 批量生成 `UGeometryCollection`（`/ShinjukuShowdown/Environment/Tochomae/Chaos/`）
全部基于 `DF_GC_Template_StaticMesh`（自动保留 `RootProxyMeshes` 与原网格材质槽，内部断面绑定 `MI_SukunaBuilding_CutCap`，开启 `bEnableNanite = true`、`ClusterConnectionType = Chaos_DelaunayTriangulation`、`bRemoveOnMaxSleep = true` + 睡眠渐隐清理、`DamageThreshold` 合理标定防角色碰碎）：

| 分组 | 对应 `SM_*` 资产（约 54 个） | 破碎粒度与参数 | 关卡默认 `AnchorMode` |
|---|---|---|---|
| **大型墙体与天桥** | `SM_Kit_ArenaWall_60m`、`SM_Kit_SkybridgeDeck_24m`、`SM_PCG_SkybridgeBay_6m`、`SM_PCG_SkybridgePier` | 60~120 块 Uniform/Voronoi（单块约 1.5~2.5 m，支持 45 cm 窄刃轰出连贯墙缝） | `PerimeterFrame`（桥墩用 `BottomBase`） |
| **中小型建筑与掩体** | 都民柱廊巨柱、报刊亭、地铁出入口、花坛、防撞栏、广场矮墙/阶梯、公交亭、排风塔、屋顶空调/冷水机 | 24~48 块 Uniform Voronoi（能局部砍出缺口，斩穿全截面则上段整体倾倒） | `BottomBase` |
| **6 栋摩天楼（`B1..B5`）** | `SM_B1..B5_Base_1F_2F`、`SM_B1..B5_Floor*`（与配对 `Glass*` 合并至同个 `GC_*` 或同步配对）、`SM_B1..B5_Roof*` | 60~100 块（单层楼结构+玻璃一起碎，不留浮空玻璃）；普通斩击只凿外墙 3D 缝 | `Base` 用 `BottomBase`；楼层用 `SkyscraperFloorBand`（仅特殊技能解锁上层） |
| **轻小街具与树木** | 榉树 A/B、行道树、护栏、绿篱、路灯、信号灯、木长椅、石墩、光柱 | 8~16 块轻量破碎，`MaximumSleepTime = (1.5, 3.0)` 快速消融 | `BottomBase` |
| **不可破坏静态基底** | 地面 DEM、道路、标线、广场地面、CleanUrbanDeck、桥梁、核心场馆、天际线环 | **不生成 GC**，保持静态 StaticMesh + 斩痕 Decal | — |

### 3.2 `L_Shinjuku_Tochomae` 与 `L_SukunaSlash_Test` 永久替换落地
1. **`Shinjuku/Kit`（27 个 `StaticMeshActor`）**：原地永久替换为 27 个常驻 `AChaosDestructibleActor`。
2. **6 栋摩天楼（`BP_B1..B5`）**：将 6 栋蓝图的底座、各层 `HISM_Struct` + `HISM_Glass` 与屋顶永久展开为按空间流送（`bIsSpatiallyLoaded = true`）的常驻 `AChaosDestructibleActor`（按 `Shinjuku/Chaos/Buildings/B1..B5` 分组，携带 `SkyscraperBuildingId`），移除重复静态 `BP_B1..B5` 避免 Z-Fighting。
3. **`BP_Shinjuku_StreetDressing` 与 11 个 `PCGVolume`**：将其生成的柱廊、连廊、屋顶设备、街具与榉树实例永久烘焙转换为常驻 `AChaosDestructibleActor`（按区域归档至 `Shinjuku/Chaos/TominPlaza`、`Skybridge`、`Roofs`、`StreetProps`、`ParkTrees`，全部 `bIsSpatiallyLoaded = true`），并禁用/移除原静态生成源防止重叠。
4. **管理器与体验资产**：关卡中移除旧 `SukunaWorldDestructionManager`，放置唯一 `ASlashScarManager` 并绑定 `DA_ChaosDestructionProfile_Tochomae`；同步将 `L_SukunaSlash_Test` 的测试建筑替换为 `AChaosDestructibleActor` 测试样板（墙体、柱子、高楼段、方块）。

---

## 4. 验证计划（TDD + 编辑器资产校验）

1. **自动化测试**（[SukunaSlashTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/SukunaSlashTest.cpp)）：
   * `ChaosAnchorModesAndCollapseGate`：验证 `BottomBase` / `PerimeterFrame` / `SkyscraperFloorBand` 锚定行为，及普通斩击不解锁摩天楼锚点、特殊权限才解锁。
   * `ChaosSlashFieldDispatch`：验证 `UChaosSlashDestructionSubsystem::ApplySlashField` 定向薄盒尺寸换算、休眠唤醒与 `ISliceableTargetInterface` 转发。
   * `SlashScarManagerPoolAndOrientation`：验证 `ASlashScarManager` 环形缓冲上限与 UE6 `MakeFromXZ` 贴花朝向。
2. **编译与全检**：`Build.bat YanGameEditor Win64 Development` 编译通过 → `AutomationTestToolset.RunTestsByFilter("StartsWith:YanGame.ShinjukuShowdown.SukunaSlash")` 全绿 → `AssetToolset.ValidateAssets` 校验所有新建 `GC_*`、`DA_ChaosDestructionProfile_Tochomae`、`GA_SukunaSlash` 与两张关卡零报错。
3. **PIE 实测**：完成后由用户在 `L_Shinjuku_Tochomae` 与 `L_SukunaSlash_Test` 中实测手感与帧率。
