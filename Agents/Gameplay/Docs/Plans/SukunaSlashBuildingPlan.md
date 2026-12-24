# 宿傩建筑斩击（SukunaSlash）技术调研与系统设计方案

## 1. 需求与硬约束

在 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/SukunaSlash/` 下新增独立的「宿傩建筑斩击」PVP 玩法体验，满足以下核心要求：

1. **任意角度真实斩开建筑**：支持任意倾角、位置将建筑物切开并产生物理滑落/倒塌表现，视觉与手感接近《咒术回战》宿傩斩击（居合切缝 → 错位滑落 → 烟尘碎石）。
2. **PVP 多人可用**：服务端权威、极低网络带宽、零明显帧率卡顿（Zero-Hitch）、支持晚加入（Join-in-Progress），大块残骸的掩体/阻挡/站立碰撞在各端保持一致。
3. **大小分级规则**：
   - 分离出的建筑块 **过小 / 过薄 / 达到最大切割代数** $\rightarrow$ **无阻挡碰撞、不可再被斩击**，降级为纯客户端表现碎屑并在数秒后消融。
   - 分离出的建筑块 **不够小** $\rightarrow$ **保留完整物理与射线碰撞、可继续被递归斩击**。
4. **严格“切出有效”规则**：斩击若未能将一块独立几何体完整切离（例如斩击深度/宽度不够未切穿、仅擦破表皮、或退化零体积薄片），则**本次斩击对该建筑完全无效**，不破坏原网格与碰撞。
5. **测试验证场景**：在测试关卡中摆放多种尺寸/厚度的可斩击建筑，覆盖斜劈倒塌、递归连切、小块降级、厚墙未切穿无效等测试场景（PIE 实测交由用户验收）。

---

## 2. 工程现状排查与社区/引擎调研结论

### 2.1 工程现状核查

- **现有 `UGameplayAbility_Slash`**（[GameplayAbility_Slash.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Abilities/GameplayAbility_Slash.h)）：基于第一人称蓄力 + 视角位移采样确定切面法线，命中 `ECC_Destructible` 时在权威端生成 Chaos Field 盒子破坏预破碎 `GeometryCollection`。该方案无法按任意平面整齐切开，也无法满足“未切穿则完全无效”和“大块递归再切”。
- **物理与网络基础设施**（[DefaultEngine.ini](file:///E:/UnrealEngine/Projecties/YanGame/Config/DefaultEngine.ini)）：项目已开启 `bTickPhysicsAsync=True`（60Hz 固定步长 `0.01667s`）与 `PhysicsPrediction=(bEnablePhysicsPrediction=True)`，具备运行 **Chaos 刚体 `EPhysicsReplicationMode::PredictiveInterpolation`** 的现成条件。
- **碰撞预设陷阱**：[DefaultEngine.ini](file:///E:/UnrealEngine/Projecties/YanGame/Config/DefaultEngine.ini) 中 `YanPawnCapsule` 对 `ECC_Destructible` 默认响应为 `ECR_Ignore`。若可斩击建筑块使用 `ECC_Destructible` 作为唯一对象通道，角色会直接穿模；因此 Interactive 级建筑块必须使用显式阻挡 `Pawn` / `Weapon` / `Weapon_Capsule` / `Weapon_Multi` / `Visibility` 的对象通道与预设。
- **UE 5.8 引擎原生运行时模块**：
  - `GeometryCore`、`GeometryFramework`（`UDynamicMeshComponent`）、`DynamicMesh`（`FMeshPlaneCut`、`FMeshConnectedComponents`、`FMeshConvexHull`、`FPlanarHoleFiller`）均为引擎内置 Runtime 模块，支持纯 C++ 在后台工作线程处理 `FDynamicMesh3`。
  - `UStaticMesh` 须开启 `bAllowCPUAccess = true`，运行时从 `RenderData->LODResources[0]` 提取网格（不依赖 Editor-Only 的 `FMeshDescription`，保证 Shipping 打包可用）。

### 2.2 四种主流方案横向对比（论坛 / GDC / Unreal Fest / UE 5.8 源码核实）

核心澄清：**“Chaos 物理引擎” ≠ “Chaos Destruction（`UGeometryCollection` 预破碎）”**。UE5 的所有刚体碰撞、堆叠、休眠、网络物理预测底层均由 Chaos 物理引擎驱动；真正的分歧在于**几何切割载体**。

| 评估维度 | 方案 A：Chaos 预破碎 `UGeometryCollection` + Field | 方案 B：运行时调用 `FractureEngine::PlaneCutter` 改 `GeometryCollection` | 方案 C：旧版 `UProceduralMeshComponent` (`SliceProceduralMesh`) | **方案 D（推荐）：`FDynamicMesh3` 确定性有界切割 + Chaos 刚体物理 + 服务端命令日志** |
|---|---|---|---|---|
| **任意角度平整斩开** | ❌ 只能沿预烘焙 Voronoi 缝隙炸裂，无整齐平口滑落感 | ⚠️ 可平切，但每次修改必须重建整个集合体 | ✅ 支持，但对非流形与复杂封口鲁棒性弱 | ✅ **最佳**：任意切面齐平切割 + 平面三角化封口 + Triplanar 钢筋混凝土断面材质 |
| **“不能切除出去完全无效”** | ❌ Field 超阈值会在表面炸坑，无法做到未切穿零损伤 | ⚠️ 需整树拷贝试切，CPU 代价极高 | ❌ 原生只支持无限平面切，极易穿透整楼 | ✅ **数学精确**：在副本上做有界边过滤切割 + `FMeshConnectedComponents` 连通分量判定；未分离则直接丢弃副本 |
| **大块碰撞递归切 / 小块去碰撞** | ❌ `SizeSpecificData` 烘焙期静态写死，无法自由递归 | ❌ `FGeometryCollectionEdit` 触发 `RecreatePhysicsState()` 重置全楼物理态 | ⚠️ 同步生成复杂碰撞主线程卡顿 | ✅ **天然契合**：按确定性体积与最小厚度实时分级；大块用 Chaos 凸包刚体继续可切，小块转纯客户端无碰撞碎屑 |
| **PVP 网络同步 & 带宽** | ⚠️ `FGeometryCollectionRepDynamicData` 碎块一多带宽飙升且小碎块漂移 | ❌ **不可行**：原生复制索引依赖静态 `RestCollection` 固定 BoneIndex | ❌ 无原生同步框架且数据过大 | ✅ **极低带宽 + 100% 拓扑一致**：仅经 `FFastArraySerializer` 复制切割指令（~36B/刀），大块刚体复用 Chaos `PredictiveInterpolation`，休眠后带宽归 0 |
| **帧率与零卡顿控制** | ✅ 破碎瞬间快，但残渣堆积易拖慢物理 Tick | ❌ 主线程重建 RenderData + PhysicsState 必卡顿 | ❌ 同步主线程切与 Cook 必卡顿 | ✅ **体感零卡顿**：针对封闭流形中低模建筑（500~3000 面），后台 `UE::Tasks` 切割 + 凸包约 0.5~2ms，隐藏在 0.08~0.12s 的宿傩“居合红痕停顿”演出窗口中 |

**结论**：采用 **方案 D（`FDynamicMesh3` 确定性有界切割 + Chaos 刚体物理 + 客户端 Debris 表现层分离）**。这是 *The Finals*（结构件权威 + 客户端碎屑分离）与 *Metal Gear Rising*（实时拓扑切割）在 UE 5.8 + Chaos NetworkPhysics 下的最佳结合。

---

## 3. 核心架构与流水线

```mermaid
flowchart TD
    Input["玩家挥刀释放<br/>UGameplayAbility_SukunaSlash"] --> Target["本地解算有界刀面<br/>Origin / Normal / AimDir / Width / Depth"]
    Target --> ServerRPC["TargetData 提交服务端权威校验"]
    ServerRPC --> BroadcastCue["立刻触发斩击刀光 / 切痕预兆 Cue<br/>(0.08~0.12s 居合停顿窗口)"]
    ServerRPC --> AsyncCut["后台工作线程 UE::Tasks<br/>对目标块 FDynamicMesh3 副本执行有界切割"]

    AsyncCut --> CheckIsland{"连通分量 >= 2 且<br/>满足切除条件？"}
    CheckIsland -->|"否（未切穿 / 擦边 / 退化）"| Discard["丢弃副本，本次切割完全无效"]
    CheckIsland -->|"是"| CapAndGrade["FPlanarHoleFiller 封口 + 截面材质 UV<br/>计算体积/厚度分级 + QuickHull 简化凸包"]

    CapAndGrade --> LogRep["写入 FSliceOperationLog<br/>(FastArray ~36B/刀复制至所有客户端)"]
    CapAndGrade --> SpawnPieces["服务端主线程提交：<br/>• 锚定块留原地（保留碰撞/可再切）<br/>• Interactive 脱离块 → 生成/池化 Chaos 刚体 PieceActor<br/>• Debris 过小块 → 服务端不生成（零开销）"]
    LogRep --> ClientReplay["各客户端用量化参数在后台线程<br/>确定性复现相同网格与凸包"]
    ClientReplay --> ClientDebris["客户端本地生成 Debris 视觉碎屑<br/>（NoCollision / 飞散 / 溶解销毁）"]
    SpawnPieces --> ChaosPhys["大块走 Chaos 60Hz 刚体模拟<br/>PredictiveInterpolation 同步，落地休眠零带宽"]
```

### 3.1 有界切割与“不能切除出去则完全无效”算法

1. **输入参数量化**：服务端先将刀面变换到目标建筑块局部空间，并对 `LocalPlaneOrigin`（0.1 cm）、`LocalPlaneNormal`、`LocalCutForward`、`HalfWidthCm`、`DepthCm` 做与网络序列化完全一致的量化，**服务端与客户端均以量化后参数作为唯一计算输入**，确保跨端拓扑与体积判定严格一致。
2. **有界边过滤（Bounded Plane Cut）**：
   - 在目标块 `FDynamicMesh3` **副本**上运行 `UE::Geometry::FMeshPlaneCut`。
   - 配置 `EdgeFilterFunc`：仅允许端点或交点落入有界刀面矩形 $[-\text{HalfWidth}, +\text{HalfWidth}] \times [0, \text{Depth}]$（附带极小边缘容差）内的网格边被分割，调用 `CutWithoutDelete(/*bSplitVerticesAtPlane=*/true)`。
   - 若建筑比刀面更宽或更深，刀面外侧的三角形依然拓扑相连。
3. **拓扑连通性判定（`FMeshConnectedComponents`）**：
   - 运行 `FindConnectedTriangles()` 提取所有独立连通分量。
   - 若分量数 `< 2` $\rightarrow$ **未切穿，直接判定无效并丢弃副本**。
4. **封闭流形封口与退化过滤**：
   - 拆出各连通分量对应的独立 `FDynamicMesh3`，对切口边界环执行 `FPlanarHoleFiller` 补面，分配独立截面 `MaterialID` 并生成 World-Scale Planar UV（支持 Triplanar 混凝土钢筋材质）。
   - 计算有符号体积 `VolumeCm3` 与局部定向包围盒尺寸（最大边、最小厚度）。剔除封口失败或体积低于数值退化阈值（`DegenerateVolumeThreshold`）的碎片。
   - 若剔除退化片后有效分量数 `< 2` $\rightarrow$ **判定无效**。
5. **地基锚定判定（Anchor Support，已确认：严格脱离地基才算有效切除）**：
   - 原始整栋建筑配置地基锚定区（`AnchorHeightCm`，如局部 `Z <= 25 cm` 的底部区域）。
   - 仅当某个连通分量继承了原锚定区且接触投影面积 $\ge$ 最小锚定面积占比时，保持 `Anchored`（静态/Kinematic，留在原地不动）；其余脱离地基的分量转为 `Dynamic`（开启 Chaos 刚体模拟并施加沿切面的滑落剪切速度与微小分离冲量）。
   - **严格脱离规则**：若源块处于 `Anchored` 状态，切分出的有效连通分量中**必须至少存在一个 `!bIsAnchored`（脱离地基）的子块**，本次切割才生效；若一刀竖劈将连地建筑分成两半但两半均仍连着地基，则视作未切离，本次切割完全无效。对已脱离地基的动态大块（`!bSourceIsAnchored`），只要完整切出 $\ge 2$ 个有效封闭子块即生效。

### 3.1.1 已拍板交互与测试配置

- **技术路线**：采用推荐方案 D（`FDynamicMesh3` 后台确定性有界切割 + Chaos 刚体物理 + 服务端命令日志同步 + 小块无碰撞降级）。
- **操作方式**：蓄力 + 挥动鼠标控角度（按住决定斩击深度与宽度，松手前视角位移决定任意切面倾角，未挥动时默认水平横斩，便于直观验证“切不穿完全无效”）。
- **测试关卡**：在 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/SukunaSlash/` 下新建独立测试图 `L_SukunaSlash_Test` 并摆放多种尺寸、厚度的测试建筑。

### 3.2 大小分级与碰撞/可斩击状态机

| 分级 | 判定条件（来自 `USliceableBuildingProfile`） | 物理与碰撞 | 可否再被斩击 | 网络与生命周期 |
|---|---|---|---|---|
| **Interactive（大块）** | `Volume >= MinInteractiveVolumeCm3` 且 `MinThickness >= MinInteractiveThicknessCm` 且 `Generation < MaxSliceGeneration` | `UDynamicMeshComponent` + 简化 Chaos 凸包（`FMeshConvexHull`，目标面数 $\le 24$，开启 `bUseAsyncCooking`）；Block `Pawn` / `Weapon` / `Visibility` / `WorldStatic` / `WorldDynamic` | ✅ 可继续被任意角度斩击 | 锚定块留在原建筑 Actor；脱离地基块绑定轻量化同步 `ASliceableBuildingPieceActor`（`PredictiveInterpolation`），落地休眠后 `DORM_DormantAll` |
| **Debris（小块）** | 低于任一交互阈值或达到最大切割代数 | `NoCollision`（不阻挡玩家、弹道与大块）；不可触发物理推挤 | ❌ 不可再被斩击 | **零服务端 Actor、零网络带宽**；纯客户端本地飞散演出 + Niagara 碎尘，`DebrisLifeSpan`（默认 3s）后缩容/溶解回收 |

### 3.3 PVP 性能与安全护栏

- **建筑资产规范**：可斩击测试建筑采用封闭流形（Watertight）中低模（500~3,000 面/栋），开启 `bAllowCPUAccess = true`，双材质槽（Slot 0 外立面、Slot 1 内部混凝土截面）。
- **后台线程与串行队列**：每栋建筑的切割请求按序排队并在 `UE::Tasks` 后台线程执行 `FDynamicMesh3` 运算，防止连斩数据竞态并避免阻塞游戏线程。
- **实体预算上限**：`USliceableBuildingProfile` 配置单栋建筑最大累计切割次数 `MaxOperationsPerBuilding` 与全局活跃动态大块上限 `MaxActiveDynamicPieces`（超限时自动淘汰最早休眠的小体量块）。
- **晚加入（JIP）重放**：客户端收到包含多条记录的 `FSliceOperationLog` 时，在后台线程批量静默重放（跳过 Debris 生成、演出延迟与粒子），快速重建当前战场的残存几何。

---

## 4. C++ 类与结构体抽象设计（待批准后实现）

所有新增运行时代码位于 `Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/` 下新建子目录 `SukunaSlash/`（按需添加 `GeometryCore`、`GeometryFramework`、`DynamicMesh` 模块依赖，不硬编码任何资产路径）。

### 4.1 核心数据类型与配置（`SukunaSlashTypes.h/.cpp`、`SliceableBuildingProfile.h`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `ESlicePieceGrade` | `UENUM` | `Interactive`（大块有碰撞可再切）、`Debris`（小块无碰撞不可切）、`Degenerate`（退化丢弃）。 |
| `FBoundedSliceRequest` | `USTRUCT` | 一次有界切割的纯值量化参数（`LocalPlaneOrigin`、`LocalPlaneNormal`、`LocalCutForward`、`HalfWidthCm`、`DepthCm`、`SliceShearImpulse`），提供 `Quantize()` 确保两端计算输入比特一致。 |
| `FSlicedPieceResult` | `struct` | 纯几何切割产出单个子块的中间结果（`FDynamicMesh3 Mesh`、`FKAggregateGeom ConvexCollision`、`double VolumeCm3`、`FVector LocalBoundsExtent`、`FVector LocalCenter`、`ESlicePieceGrade Grade`、`bool bIsAnchored`）。 |
| `FSliceOperationRecord` / `FSliceOperationLog` | `FFastArraySerializer` | 网络复制的确定性切割指令日志，记录 `OperationId`、`SourcePieceId`、量化切面参数、`FirstChildPieceId` 与 `ChildFlags` 位图；支持增量同步与晚加入重放。 |
| `USliceableBuildingProfile` | `UPrimaryDataAsset` | 策划可调参数资产：大小阈值（`MinInteractiveVolumeCm3`、`MinInteractiveThicknessCm`、`MaxSliceGeneration`）、锚定高度 `AnchorHeightCm`、居合滑落延迟 `SlideDelaySeconds`、剪切速度与分离冲量、截面材质 `CutCapMaterial`、Debris 存活时长、凸包目标面数、全局实体预算。 |
| `SukunaSlashGameplayTags` | Native Tags | `Ability.ShinjukuShowdown.SukunaSlash`、`GameplayCue.ShinjukuShowdown.SukunaSlash.SlashArc`、`GameplayCue.ShinjukuShowdown.SukunaSlash.CutCrack`、`GameplayCue.ShinjukuShowdown.SukunaSlash.DebrisBurst`。 |

### 4.2 纯几何算法引擎（`MeshSliceSolver.h/.cpp`，无 World/Actor 依赖，便于纯 TDD 单测）

| 符号 | 类型 | 职责 |
|---|---|---|
| `FMeshSliceSolver` | 纯静态工具类 | 1. `BuildDynamicMeshFromStaticMesh(const UStaticMesh&, FDynamicMesh3& OutMesh)`：基于 `RenderData` 提取封闭网格；<br>2. `ExecuteBoundedSlice(const FDynamicMesh3& SourceMesh, const FBoundedSliceRequest& Request, const FMeshSliceSolverConfig& Config, TArray<FSlicedPieceResult>& OutResults)`：在副本上执行有界 `FMeshPlaneCut` → `FMeshConnectedComponents` → 连通性/有效性裁决 → `FPlanarHoleFiller` 封口与截面 UV → 体积/厚度分级 → 锚定检查 → 确定性排序 → `FMeshConvexHull` 生成简单凸包；<br>3. 线程安全，可直接投递至 `UE::Tasks` 后台线程执行。 |

### 4.3 建筑管理与动态刚体子块（`SliceableBuildingActor.h/.cpp`、`SliceableBuildingPieceActor.h/.cpp`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `ISliceableTargetInterface` | `UINTERFACE` | 统一可斩击目标契约（建筑主体与切出的大块子 Actor 均实现），提供 `TrySubmitWorldSlice(const FWorldBoundedSlash&)` 与 `GetOwningBuilding()` / `GetPieceId()`，使技能层与具体 Actor 解耦。 |
| `ASliceableBuildingActor` | `AActor` | 一栋可斩击建筑的权威根节点：持有静态源 `UStaticMesh` 引用、`USliceableBuildingProfile`、`FSliceOperationLog` 复制日志、锚定底座的 `UDynamicMeshComponent` 及所有活跃 Piece 的索引表；管理后台异步切割队列、客户端确定性重放、以及纯客户端 Debris 碎屑池化表现。 |
| `ASliceableBuildingPieceActor` | `AActor` | 脱离地基的 Interactive 大块刚体同步载体：仅复制极小元数据（`OwningBuilding`、`PieceId`、`bSimulatingPhysics`）及 Chaos `PredictiveInterpolation` 刚体变换；本地自动向 `OwningBuilding` 认领对应 `PieceId` 的 `UDynamicMesh` 与凸包碰撞；落地休眠后切入 `DORM_DormantAll`；实现 `ISliceableTargetInterface` 支持递归再切。 |
| `USliceDebrisVisualComponent` | 轻量本地组件/对象池 | 纯客户端管理被降级的 `Debris` 小块：使用 `NoCollision` 的 `UDynamicMeshComponent` 做抛体/翻滚飞散表现，定时溶解销毁并回收，零服务端与网络开销。 |

### 4.4 宿傩斩击能力（`GameplayAbility_SukunaSlash.h/.cpp`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `UGameplayAbility_SukunaSlash` | `UGameplayAbility_RangedWeapon`（或 `UModularGameplayAbility`） | 实现宿傩建筑斩击能力：采样挥刀平面与蓄力深度/宽度（或按确认后的操作模式）、在客户端构建 `FWorldBoundedSlash` 并提交 TargetData 至服务端；服务端校验后同时对路径上敌方 Pawn 结算伤害（若配置 GE）、对命中的 `ISliceableTargetInterface` 建筑块提交有界切割请求，并触发斩击刀光与切痕 GameplayCue。 |

---

## 5. 编辑器资产与测试关卡规划（经 Live Unreal MCP 配置）

在 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/SukunaSlash/` 下创建并配置（C++ 零硬编码路径，全部资产间通过属性绑定）：

1. **Experience 与输入/技能资产**：
   - `Experience_SukunaSlash`（`UModularExperienceDefinition`）
   - `PawnData_SukunaSlash`、`AbilitySet_SukunaSlash`、`InputConfig_SukunaSlash`、`IMC_SukunaSlash`、`IA_SukunaSlash`
   - `GA_SukunaSlash`（继承 `UGameplayAbility_SukunaSlash`，配置射程、宽深参数、刀光 Cue Tag、伤害 GE）
2. **建筑配置与测试蓝图**：
   - `DA_SliceableBuildingProfile_Default`（可交互最小体积/厚度、最大代数、滑落延迟、截面材质等）
   - `MI_CutCap_Concrete`（World-Aligned / Triplanar 截面材质，清晰区分外立面与被斩开的内部截面）
   - `BP_SliceableBuilding_Tower`（高楼）、`BP_SliceableBuilding_ThickWall`（厚墙体，用于验证未切穿无效）、`BP_SliceableBuilding_Pillar`（细长立柱，用于验证多次切碎后自动降级为无碰撞小块）
   - 确保测试用 `UStaticMesh` 开启 `bAllowCPUAccess = true` 且为封闭流形。
3. **测试关卡（摆放多栋测试建筑）**：
   - 摆放 4~6 栋不同高度、宽度、厚度的可斩击测试建筑（高楼、宽厚墙、立柱组、双层架构），以及明确标识的 PlayerStart，开箱即测。

---

## 6. TDD 与验证计划

在 `Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/SukunaSlashTest.cpp` 先编写自动化单元测试，再实现逻辑：

1. **有界切割有效性单测**：
   - 刀面深度不足以切穿盒子 $\rightarrow$ 返回 `0` 个产出块（完全无效，原网格不变）；
   - 刀面完全切穿盒子（水平、45° 斜切、削掉一角） $\rightarrow$ 精确产出 `2` 个封闭流形子块，且两子块总体积之和与原体积误差 $< 1\%$；
   - 擦边退化切割 $\rightarrow$ 过滤退化片并判定无效。
2. **大小分级与递归切割单测**：
   - 大块判定为 `Interactive`（生成有效非空凸包碰撞），对其再执行二阶、三阶递归切割均成功；
   - 切出小角或切至低于阈值/达到 `MaxSliceGeneration` $\rightarrow$ 判定为 `Debris`（不生成阻挡凸包、标记不可再切）。
3. **地基锚定判定单测**：
   - 横切/斜切高楼上部 $\rightarrow$ 下半截 `bIsAnchored = true`，上半截 `bIsAnchored = false`。
4. **确定性与网络序列化单测**：
   - `FBoundedSliceRequest` 与 `FSliceOperationRecord` 经过 `NetSerialize` 往返后，两端独立运行 `FMeshSliceSolver::ExecuteBoundedSlice` 产出的子块数量、排序顺序、体积、分级及锚定标志 100% 一致；
   - 模拟晚加入客户端连续重放 5 条切割日志，最终残余拓扑与实时端完全一致。
5. **编译与资产验证**：
   - 使用 `Build.bat YanGameEditor Win64 Development` 编译通过；
   - 运行 `YanGame.ShinjukuShowdown.SukunaSlash` 全部自动化测试；
   - 通过 Unreal MCP 配置资产与测试关卡并逐项回读 + `AssetToolset.ValidateAssets`；
   - PIE（单机与多人客户端/服务端）实测交付用户验收。
