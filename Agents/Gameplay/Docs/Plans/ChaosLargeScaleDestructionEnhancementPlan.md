# Chaos 大规模场景破坏增强方案（StripOnCook / GPU 二级碎屑 / 逐块距离场代理 / 流形校验与多材质切割）

借鉴 UFSH2024《漫威争锋》Chaos 破坏优化实践，结合 YanGame 当前 UE6 + `ShinjukuShowdown`（单层一级 `GC_*` + 有界单面断连切割）架构，落地以下 4 项工程能力，同时保持纯 C++ 逻辑、数据资产驱动、零硬编码路径与 UE6 零引擎源码侵入。

---

## 0. 现状基线与 UE6 源码核查结论

1. **内存裁剪现状**：`ShinjukuShowdown/Content/Environment/Tochomae/Chaos/` 现有 66 个 `GC_*` 资产默认 `bStripOnCook = false`。UE6 源码（`GeometryCollectionObject.cpp` / `GeometryCollectionRenderData.cpp`）已将 `bStripOnCook`（Strip Source Data On Cook）与 `bStripRenderDataOnCook` 分离；仅开启 `bStripOnCook = true` 时会在 Cook 阶段剥离 `Geometry`/`Vertices`/`Faces` 源数据并将 `BoundingBox` 拷贝至 `TransformGroup`，完整保留渲染数据与 Chaos 物理/连接图属性。需同步在 `AChaosDestructibleActor` 开启 `bUseRootProxyForNavigation = true`，防止 Cook 后导航网格导出警告。
2. **距离场与 Lumen 现状**：`DefaultEngine.ini` 已启用 `r.GenerateMeshDistanceFields = True`；UE6 `FGeometryCollectionSceneProxy` 仍不支持 Mesh Distance Field 与 Lumen Card。`FPrimitiveSceneProxy` 与 `FInstancedStaticMeshSceneProxy`（`PrimitiveSceneProxy.cpp:1722`、`InstancedStaticMesh.cpp:2243,4587`）原生支持 `bHiddenInGame = true` + `bAffectDistanceFieldLighting = true` + `bAffectDynamicIndirectLighting = true` + `bAffectIndirectLightingWhileHidden = true`，可在零主 Pass 渲染、零阴影、零碰撞下逐实例注入 Global Distance Field 与 Lumen Scene。
3. **Niagara GPU 与 Chaos Field 现状**：UE6 内置 `ChaosNiagara` 插件（默认启用）提供 `UNiagaraDataInterfacePhysicsField`（支持 GPU 采样 `UWorld::PhysicsField`）与 GPU Distance Field 碰撞；原生 `GenerateCollisionEvent` 仍限于 CPU Emitter。
4. **资产生产管线现状**：当前 `GC_*` 统一通过 UE6 Dataflow（`DF_Tochomae_SingleMeshFracture`）生成；`ShinjukuShowdown` 仅有 `ShinjukuShowdownRuntime` 模块，尚无 Editor 模块承载资产校验与自定义 Dataflow 节点。

---

## 1. 功能 1：`Strip Source Data On Cook` 全量开启与防回归校验

* **批量资产更新**：签出并修改 `ShinjukuShowdown/Content/Environment/Tochomae/Chaos/` 下全部 66 个 `GC_*` 资产：
  * `bStripOnCook = true`
  * `bStripRenderDataOnCook = false`
* **组件协同**：在 `AChaosDestructibleActor` 构造与 `PreRegisterAllComponents()` 中设置 `GCComp->bUseRootProxyForNavigation = true`。
* **防回归校验**：纳入功能 4 的 `UChaosFractureMeshValidator`，对任意新增/修改的 `UGeometryCollection` 自动检查 `bStripOnCook == true && bStripRenderDataOnCook == false`（以及禁止 `bRemoveOnMaxSleep && bAutomaticCrumblePartialClusters` 同时启用）。

---

## 2. 功能 2：二级碎块剥离至 Niagara（GPU 距离场碰撞 + 响应 Chaos Field）

保留现有 `GC_*` 单层一级碎块架构，将细碎石渣/木屑/玻璃渣与切口烟尘全部交给 GPU Niagara 模拟，零 CPU 刚体开销。

### 2.1 C++ 类与结构体职责（`ShinjukuShowdownRuntime/Public/SukunaSlash/`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `FChaosSecondaryDebrisBurst` | `USTRUCT` | 描述一次二级碎屑爆发事件：切口/断裂位置、切面法线、切向推进方向、切口半宽/半深、继承速度、生成数量、碎屑尺度、`EPhysicalSurface` 材质类型。 |
| `UChaosDestructionProfile`（扩展） | `UPrimaryDataAsset` | 新增 `SecondaryDebris` 配置组：`DefaultSecondaryDebrisSystem`、`SurfaceSecondaryDebrisOverrides`（按 `EPhysicalSurface` 映射不同材质碎屑 Niagara 资产）、`MaxSecondaryDebrisBurstsPerFrame`（同帧节流上限）、`SeamDebrisCountPerMeter`、`MaxSecondaryDebrisDistanceCm`、`GPUPhysicsFieldImpulseMultiplier`、`GPUPhysicsFieldRadiusScale`。 |
| `UChaosSlashDestructionSubsystem`（扩展） | `UWorldSubsystem` | 1. 维护按 `UNiagaraSystem*` 键索引的池化常驻 `UNiagaraComponent`（无频繁 Actor 生成销毁）；<br>2. 在 `FlushPendingCutResults`（切口断连/集群分裂）与 `SubmitSecondaryDebrisBurst`（可由 `AChaosDestructibleActor::OnChaosBreakEvent` 调用）处做距离剔除与每帧预算限流后，向池化 Niagara 注入本次爆发参数触发 GPU 粒子生成；<br>3. 提供公开接口 `SubmitTransientGPUPhysicsField(...)`：每次斩击（及五条悟苍/赫等技能可扩展调用）通过 `UWorld::PhysicsField->AddTransientCommand(..., /*bIsGPUField=*/true)` 注入有界 GPU 向量速度/力场，驱动全图飞行中的 GPU 二级碎屑实时受力飞散。 |
| `AChaosDestructibleActor`（扩展） | `AGeometryCollectionActor` | 绑定 `GCComp->OnChaosBreakEvent`；当一级碎块发生常规破碎时汇总为 `FChaosSecondaryDebrisBurst` 提交给 `UChaosSlashDestructionSubsystem`（客户端同样响应本地破碎与重放断连，无需额外网络同步碎屑）。 |

### 2.2 Niagara 资产配置（`/ShinjukuShowdown/FX/ChaosDestruction/`）

通过 `NiagaraToolset_System` 创建并编译校验：
* **`NS_ChaosSecondaryDebris_GPU`**：
  * **Emitter 1（`GPU_MeshDebris`）**：`SimTarget = GPUComputeSim`、`Mesh Renderer`（多形态碎石/木块/玻璃碎片 StaticMesh 列表），Particle Spawn 读取 User Parameters（爆发位置、切面范围、切向/法向初速度、随机缩放与初始角速度）；Particle Update 依次执行：重力 + **`UNiagaraDataInterfacePhysicsField`（采样世界 GPU `Field_LinearVelocity` / `Field_LinearForce`）** + **GPU Distance Field `Collision`**（反弹、摩擦、落地角速度阻尼） + `Solve Forces and Velocity`。
  * **Emitter 2（`GPU_SeamDust`）**：`SimTarget = GPUComputeSim`、`Sprite Renderer`，沿切缝爆发烟尘微粒并同步采样 `PhysicsField` 与重力阻力，形成切口爆发层次。
* 绑定至 `DA_ChaosDestructionProfile_Tochomae::DefaultSecondaryDebrisSystem`（C++ 零硬编码资产路径）。

---

## 3. 功能 3：Lumen 辅助 Static Mesh 距离场挂接（逐一级碎块动态更新）

### 3.1 C++ 类与结构体职责（`ShinjukuShowdownRuntime/Public/SukunaSlash/`）

| 符号 | 类型 | 职责 |
|---|---|---|
| `EChaosDistanceFieldSyncMode` | `UENUM` | 脱离碎块的辅助距离场行为：`HideOnDetach`（默认：脱离或移位超阈值即移除/归零该碎块实例，立刻透光与开启 GPU 碰撞通道）、`TrackWhileMoving`（可选：低频同步动态大块变换直到休眠/销毁）。 |
| `FChaosChunkDistanceFieldProxyEntry` | `USTRUCT` | 单块一级碎块的代理映射项：`TransformIndex`、`ProxyMesh`（可选逐块简化 SM，留空回退默认共享单位盒 SM）、`LocalTransform`、`MaterialOverride`（近似表面颜色供 Lumen Surface Cache 采样）。 |
| `UChaosDistanceFieldProxyDataAsset` | `UPrimaryDataAsset` | 可选的逐资产距离场代理配置（挂接在重点英雄建筑或自定义外观材质建筑上）；普通建筑无需手动配置该资产，运行时自动按 `RestCollection` 一级碎块局部 `BoundingBox` 生成实例。 |
| `UChaosDistanceFieldProxyComponent` | `USceneComponent` | 挂载于 `AChaosDestructibleActor` 的轻量事件驱动组件（默认 `bCanEverTick = false`）：<br>1. `RebuildFromRestCollection()`：读取 `UGeometryCollection` 全部一级有效叶碎块的局部变换与 `BoundingBox`（或 `ProxyDataAsset` 覆写），在一个/按材质分组的 `UInstancedStaticMeshComponent` 中批量创建实例；<br>2. 统一配置隐藏距离场标志：`SetHiddenInGame(true)`、`SetCastShadow(false)`、`SetCollisionEnabled(NoCollision)`、`bAffectDistanceFieldLighting = true`、`bAffectDynamicIndirectLighting = true`、`bAffectIndirectLightingWhileHidden = true`；<br>3. `NotifyChunksDetached(TConstArrayView<int32> TransformIndices)`：收到 `ChaosSlashDestructionSubsystem` 集群分裂脱离或 `OnChaosBreakEvent` 通知时，精准将已脱离动态碎块对应的 ISM 实例隐藏（置零缩放/移除并刷新渲染状态），未脱离的锚定/完整部分保持原位，双端本地确定性同步、零网络开销。 |
| `UChaosDestructionProfile`（扩展） | `UPrimaryDataAsset` | 新增 `DistanceFieldProxy` 配置组：`DefaultUnitBoxProxyMesh`（指向开启 `bGenerateMeshDistanceField` 的单位立方体静态网格，零硬编码路径）、`bEnableDistanceFieldProxy`、`DistanceFieldSyncMode`、`MinChunkExtentCmForProxy`（过滤过小碎粒避免污染距离场）。 |

---

## 4. 功能 4：静态模型流形检查 + 额外 UV 驱动混合多材质切割

在 `ShinjukuShowdown` 插件中新增仅编辑器模块 **`ShinjukuShowdownEditor`**（`Type: "Editor"`，仅在编辑器构建，零 Runtime/Shipping 负担），承载流形检查、资产校验器与自定义 UE6 Dataflow 节点。

### 4.1 静态模型流形合规性检查

| 符号 | 类型 | 职责 |
|---|---|---|
| `FStaticMeshManifoldAuditReport` | `USTRUCT` | 结构化合规报告：`TTypeNonManifoldEdgeCount`（共享三角形 $\ge 3$ 的 T 型边）、`OpenBoundaryEdgeCount`（非封闭开放边）、`InternalFaceCount`（重复/重合面及闭合壳内多余面）、`InconsistentOrientationEdgeCount`（相邻面绕序相反导致法线反向的边）、`BowtieNonManifoldVertexCount`（共顶点相连的分离扇面顶点）、`DegenerateTriangleCount`（零面积退化面）、`bIsFractureReady` 与详细错误列表。 |
| `FStaticMeshManifoldAnalyzer` | 纯 C++ 静态分析类 | 直接分析 `FMeshDescription` / `FDynamicMesh3` 或 `UStaticMesh`（LOD 0），产出 `FStaticMeshManifoldAuditReport`；不依赖编辑器 UI，支持自动化测试直接构造各类缺陷网格验证。 |
| `UChaosFractureMeshValidator` | `UEditorValidatorBase` | 注册至 UE `DataValidation` 子系统：1. 校验被 `UGeometryCollection` 引用的源 `UStaticMesh`（及指定目录破坏源模型）的流形合规性；2. 校验 `UGeometryCollection` 的 `bStripOnCook == true && !bStripRenderDataOnCook` 及 `!(bRemoveOnMaxSleep && bAutomaticCrumblePartialClusters)`。 |
| `UChaosFracturePipelineLibrary` | `UBlueprintFunctionLibrary` | 暴露给编辑器脚本/MCP/蓝图的只读审计与辅助函数：`AuditStaticMeshManifold(UStaticMesh*)`、`BatchAuditFolderStaticMeshes(FolderPath)`、以及为 `StaticMesh` 写入/读取额外 UV 通道材质分组标记的辅助工具。 |

### 4.2 额外 UV 通道驱动的混合多材质切割（UE6 原生 Dataflow 节点）

完整复刻“额外 UV 标记 → 解析 `Fracture_Type` → 按材质类型差异化切割与断面噪音 → 移除临时 UV 导回 GC”管线，原生运行于 UE6 Dataflow（无需 Houdini，同时兼容 Blender/Houdini 导出的额外 UV 网格）：

| 符号 | 类型 | 职责 |
|---|---|---|
| `EChaosFractureMaterialPattern` | `UENUM` | 材质切割样式：`UniformVoronoi`（混凝土/石材）、`WoodSplinter`（沿主轴拉伸的木质条片切割）、`RadialShatter`（玻璃/脆性材质径向裂纹）、`BrickGrid`（砖墙/砌块切割）。 |
| `FChaosFractureMaterialPreset` | `USTRUCT` | 单个 `Fracture_Type` 对应的切割参数：`FractureTypeId`、`Pattern`、`SiteCount`、`NoiseAmplitude`、`NoiseFrequency`、`OctaveNumber`、`InternalMaterial`（该材质专属断面材质）、`WoodStretchAxis`（木质拉伸方向与倍率）。 |
| `FExtractFractureTypeFromUVDataflowNode` | `FDataflowNode` | Dataflow 节点（`GeometryCollection|Fracture`）：从 `Collection` 指定额外 UV 通道（`SourceUVChannel`，默认最后一层；若不存在可按 `bFallbackToMaterialIndex` 自动退回按材质槽分组）解码每个面/拓扑连通块的 `Fracture_Type` 写入 `TransformGroup`/`FacesGroup` 整型属性，并将不同 `Fracture_Type` 的拓扑面拆分为独立一级 Transform 组，方便后续分材质切割；支持勾选 `bRemoveSourceUVChannel = true` 切前/切后自动移除临时 UV。 |
| `FMultiMaterialFractureDataflowNode` | `FDataflowNode` | Dataflow 节点（`GeometryCollection|Fracture`）：读取 `FractureType` 属性与 `TArray<FChaosFractureMaterialPreset>` 配置表，借助 `FractureEngine`（`FFractureEngineFracturing::VoronoiFracture` / `SliceCutter` / `BrickCutter`）对各材质拓扑组分别执行对应模式切割、断面噪音与专属内部断面材质赋值，最终汇总为统一单层一级 `FManagedArrayCollection` 并可选清除临时 UV 通道。 |

* **Dataflow 模板资产**：在 `/ShinjukuShowdown/Environment/Tochomae/Chaos/` 新建 `DF_Tochomae_MultiMaterialFracture`（与原 `DF_Tochomae_SingleMeshFracture` 并存不破坏旧资产），预设 `Type 0 = 混凝土（UniformVoronoi）`、`Type 1 = 木质（WoodSplinter）`、`Type 2 = 玻璃（RadialShatter）`。

---

## 5. 实施顺序与 TDD 验证计划

严格遵守 TDD（先写测试再实现）与增量编译验证：

1. **阶段 A — `ShinjukuShowdownEditor` 模块搭建 + 功能 4（流形分析与 Dataflow 节点）+ 功能 1（66 个 GC 开启 `bStripOnCook`）**：
   * 在 `ShinjukuShowdown.uplugin` 注册 `ShinjukuShowdownEditor`（Editor 模块）；
   * 先在 `ShinjukuShowdownEditor` 编写自动化测试 `YanGame.ShinjukuShowdown.ChaosPipeline.*`：
     * `ManifoldAnalyzerDetectsAllFiveDefects`：程序化构造 6 组网格（合法封闭盒、T 型边、开放缺口盒、内部多余面、反向法线相邻面、共顶点领结双盒），逐一断言精确检出；
     * `UVMultiMaterialFracturePipeline`：程序化构造含双材质 UV 标记的复合网格，执行 `FExtractFractureTypeFromUVDataflowNode` + `FMultiMaterialFractureDataflowNode`，验证两区域生成差异化碎块数/内部断面材质且临时 UV 被成功移除；
     * `AllTochomaeGCStripSourceDataAudit`：遍历全部 66 个 `GC_*` 资产断言 `bStripOnCook == true && !bStripRenderDataOnCook`。
   * 实现功能 4 代码、批量开启 66 个 `GC_*` 的 `bStripOnCook = true`、创建 `DF_Tochomae_MultiMaterialFracture`。
2. **阶段 B — 功能 2（Niagara GPU 二级碎屑 + GPU PhysicsField 桥接）与功能 3（逐块隐藏 SM 距离场代理）**：
   * 先在 `SukunaSlashTest.cpp` 新增自动化测试：
     * `SecondaryDebrisBurstAndGPUPhysicsField`：验证断连/破碎触发 `FChaosSecondaryDebrisBurst` 节流、池化组件复用，以及 `SubmitTransientGPUPhysicsField` 成功向 `UWorld::PhysicsField` 写入有界 GPU 命令；
     * `DistanceFieldProxySyncOnDetach`：验证 `UChaosDistanceFieldProxyComponent` 为真实 `GC_PCG_TominColonnadePier` 按一级碎块数量生成隐藏 ISM 代理（且 `bHiddenInGame`、`bAffectDistanceFieldLighting`、`bAffectDynamicIndirectLighting`、`bAffectIndirectLightingWhileHidden` 全为 `true`、无碰撞/无阴影），单面切开后脱离集群的对应实例被精准隐藏，而锚定基底实例完整保留。
   * 实现功能 2 & 功能 3 C++ 代码；
   * 通过 `NiagaraToolset_System` 创建并编译校验 `NS_ChaosSecondaryDebris_GPU`，配置 `DA_ChaosDestructionProfile_Tochomae`（绑定默认单位盒距离场代理网格与 GPU 碎屑系统）。
3. **全量验证**：
   * 关闭编辑器并用 `Build.bat YanGameEditor Win64 Development` 零警告/零错误编译；
   * 运行 `YanGame.ShinjukuShowdown.SukunaSlash` 与 `YanGame.ShinjukuShowdown.ChaosPipeline` 全部自动化测试 100% 通过；
   * 使用 `AssetToolset.ValidateAssets` 校验新增/修改资产，并启动编辑器载入 `L_SukunaSlash_Test` 供用户 PIE 实测。
