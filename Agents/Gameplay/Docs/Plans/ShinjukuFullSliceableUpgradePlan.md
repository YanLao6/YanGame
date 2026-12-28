# `L_Shinjuku_Tochomae` 全场景可斩（宿傩斩击四级分层破坏）改造方案

## 1. 目标与核心原则

将 `/ShinjukuShowdown/Maps/L_Shinjuku_Tochomae` 改造为“视觉与交互上整张新宿都厅前皆可被 `UGameplayAbility_SukunaSlash` 斩击破坏”的 PVP 实战关卡，同时避免静态网格全量动态化带来的内存、DrawCall、凸包空气墙与网络复制坍塌：

1. **未受击零开销（Lazy Promotion）**：保留现有全部 `StaticMeshActor`、6 栋 `BP_B1..B5` HISM 楼层、11 个 `PCGVolume` ISM 与 `BP_Shinjuku_StreetDressing` HISM，维持 Nanite、实例化合批与原始精准碰撞。
2. **四级分层破坏（Tier 1–4）**：按物体尺度、拓扑特性与玩法价值分流处理，确保玩家视线内任何目标被斩中都有贴合刀面倾角的即时破坏反馈。
3. **严格数据驱动**：资产分类规则、截面与斩痕材质、摩天楼坍塌阈值、全局刚体与实体化预算全部收口至 `USliceableWorldProfile` DataAsset，C++ 零硬编码资产路径。
4. **多人 PVP 确定性与零卡顿**：全图仅 1 个常驻同步管理器 `ASliceableWorldDestructionManager` 经 `FFastArraySerializer` 同步破坏事件；客户端几何切片全面移至 `UE::Tasks` 后台线程执行；动态刚体受全局硬上限保护。

---

## 2. 四级破坏矩阵（映射至 `L_Shinjuku_Tochomae` 资产）

| 分级 | 适用资产 | 运行时行为 | 碰撞与网络开销 |
|---|---|---|---|
| **Tier 1：真·任意角度切割 (`Tier1_InteractiveSlice`)** | 都民广场 24 根柱廊巨柱、21 段广场矮墙、19 节空中玻璃连廊与 4 根承重柱、65 台屋顶设备、27 个 PVP 掩体（岗亭/排风亭/花坛/防撞栏/台阶/竞技场围墙） | 首次被斩中时原地隐藏原静态体/ISM 实例（零缩放 + 关单实例碰撞，不漂移索引），按需生成 `ASliceableBuildingActor` 并继承全部材质覆写；若首刀未切穿则无损回滚原静态体并在入射处留斩痕；切穿则产生可再斩 Chaos 刚体大块与无碰撞 Debris | 未斩前 0 额外开销；已升级体走空间相关性 + 休眠；受全局活跃刚体硬上限管理 |
| **Tier 2：摩天楼分层可斩 + 塔体滑落坍塌 (`Tier2_SkyscraperSection`)** | 6 栋地标摩天楼 `BP_B1_Sumitomo`、`BP_B2a_MetroHall`、`BP_B2b_Assembly`、`BP_B3_Hyatt`、`BP_B4_Mitsui`、`BP_B5_Keio`（`SMC_Base`、`HISM_Struct*`、配对 `HISM_Glass*`、`SMC_Roof*`） | 轻/中斩：若命中边角可切离则实时切块滑落；未切穿大楼正面则留深邃建筑斩痕 Decal + 混凝土/玻璃飞溅碎块并累计结构损伤。满蓄力强斩或同高度损伤达阈值时，真实斜切切口所在层并自动配对隐藏同塔楼上方所有 `Struct`/`Glass`/`Roof` 与屋顶设备，生成一个沿真实切面倾角错位滑落、倾斜轰塌的整段上层塔体 | 塔体复用原 `UStaticMesh` 实例化渲染，仅切口层做动态切片，单次坍塌事件仅 ~48 字节同步 |
| **Tier 3：轻小街具/树木双半劈开 (`Tier3_CosmeticProp`)** | 护栏、路灯、信号灯、长椅、柱桩、绿篱、335 棵日漫榉树（`BP_Shinjuku_StreetDressing`、`PCGVol_StreetSplineKit`、`PCGVol_Park_*`） | 不阻断刀光射线（可一刀穿透整排街具继续切后方建筑）；服务端隐藏对应 ISM 实例并记录约 36 字节事件；各客户端在后台线程对源网格做无封口限制的轻量双半劈开，下截留原地成残桩、上截按刀面倾角翻滚飞散并渐隐 | 零服务端刚体、零凸包、零网络物理包 |
| **Tier 4：不可切基底与远景 (`Tier4_SurfaceScar`)** | 地面 DEM、道路、标线、都民广场地面、UrbanDeck、桥梁、核心场馆、外圈天际线环 | 保持原始静态碰撞不可破坏；沿刀面与表面交线生成池化宿傩斩痕 Decal（`MI_SukunaSlash_ScarDecal`，循环上限 128 条）与沿线碎石飞散视觉 | 零拓扑破坏、永无空气墙与坠落虚空风险 |

---

## 3. 核心 C++ 类与结构体抽象

### 3.1 新增类型（`Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/.../SukunaSlash/`）

| 符号 | 职责 |
|---|---|
| `ESliceSurfaceTier` | 四级破坏枚举（`Tier1_InteractiveSlice`、`Tier2_SkyscraperSection`、`Tier3_CosmeticProp`、`Tier4_SurfaceScar`、`Ignore`）。 |
| `FWorldSliceTargetRef` | 基于地图静态 Actor 指针（NetGUID）、组件名与 ISM `InstanceIndex` 的稳定低带宽跨端寻址结构。 |
| `FWorldDestructionEventRecord` / `FWorldDestructionLog` | `FFastArraySerializer` 增量同步日志，统一承载 Tier 1 升级隐藏、Tier 2 摩天楼塔体断层滑落、Tier 3 轻小劈砍、Tier 4 斩痕 Decal 四类确定性破坏事件及 JIP 晚加入重放。 |
| `USliceableWorldProfile` | `UPrimaryDataAsset`：集中配置 Mesh/关键词 → `ESliceSurfaceTier` 分类规则、Tier 1/2 `USliceableBuildingProfile`、摩天楼坍塌阈值与滑落参数、Tier 3 残桩与飞散参数、Tier 4 斩痕材质与上限、以及全局活跃刚体与升级体预算。 |
| `ASliceableWorldDestructionManager` | 关卡唯一权威破坏协调器：解析命中目标分级、管理原静态体/ISM 实例无损隐藏与回滚、执行 Tier 1 按需实体化、调度 Tier 2 摩天楼上层塔体配对隐藏与滑落坍塌体、驱动客户端 Tier 3 后台异步双半劈砍、维护 Tier 4 斩痕 Decal 对象池，并强制执行全局动态刚体预算。 |

### 3.2 已有底层类升级（约 1/3 投入基础组件优化）

| 符号 | 升级要点 |
|---|---|
| `FMeshSliceSolver` | 1. `CapSubMeshCutLoops` 仅对落在切平面容差带内的开放边界环封口，彻底兼容带底面敞口或微小缝隙的真实建筑资产；<br>2. 新增 `bAllowOpenSourceMeshFallback` 稳健体积估算路径；<br>3. 新增 `ExecuteCosmeticPlaneSplit`（Tier 3 非封闭双半快速劈开，零凸包零封口阻塞）；<br>4. 新增 `BuildDynamicMeshFromStaticMeshList` 支持将摩天楼同层 `Struct + Glass` 合并构建为统一动态网格。 |
| `ASliceableBuildingActor` | 1. 客户端日志重放改为 `UE::Tasks` 后台线程批量计算 → 回 GameThread 提交，消除连斩与 JIP 主线程卡顿；<br>2. 按 Profile 启用空间相关性（告别全图 `bAlwaysRelevant`）；<br>3. 支持运行时按需初始化（含材质覆写继承、外部网格输入、首刀无效回滚回调）；<br>4. 新建 `ASliceableBuildingPieceActor` 时向全局管理器登记并服从全局刚体总上限。 |
| `UGameplayAbility_SukunaSlash` | 扇区多射线同时识别 `ISliceableTargetInterface` 与普通世界静态体/ISM；Tier 3 轻小街具允许射线穿透继续斩击后方目标；将命中记录连同 `ChargeAlpha` 提交给 `ASliceableWorldDestructionManager` 统一分流结算。 |

---

## 4. 验证与资产配置计划

1. **TDD 单元测试**（[SukunaSlashTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/SukunaSlashTest.cpp)）：覆盖开放源网格稳健切割、Tier 3 双半快速劈开、ISM 实例原地隐藏/回滚、Tier 1 按需升级与首刀未切穿无损回滚、Tier 2 摩天楼塔体配对坍塌判定、Tier 4 斩痕池化上限与全局动态刚体硬上限淘汰。
2. **编译与测试**：`Build.bat YanGameEditor Win64 Development` 编译通过并跑通全部 `YanGame.ShinjukuShowdown.SukunaSlash.*` 测试。
3. **Live Unreal MCP 资产与关卡改造**：
   - 批量为 Tier 1/2/3 涉及的 `SM_*` 开启 `bAllowCPUAccess = true`（不触碰 Tier 4 地形/路网/天际线）；
   - 创建 `M_SukunaSlash_ScarDecal` / `MI_SukunaSlash_ScarDecal`、`DA_SliceableBuildingProfile_Tochomae_Tier1`、`DA_SliceableWorldProfile_Tochomae`；
   - 在 `L_Shinjuku_Tochomae` 中放置并绑定 `ASliceableWorldDestructionManager`，适度优化 `GA_SukunaSlash` 射程与范围；
   - 回读全部已改资产并执行 `AssetToolset.ValidateAssets`；PIE 实测交由用户验收。
