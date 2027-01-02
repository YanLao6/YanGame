---
name: ue-gameplaydev-rule
description: Read when coding and performing gameplay development
targets:
  - '*'
---
# Gameplay 开发规则与约束
## 编码约束（Coding Constraints）

- 查阅相关 UE 类（UE Classes），确保模块之间保持低耦合（Loose Coupling）。
- 先建立抽象，再编写代码：在编写代码之前，清晰说明相关类（Class）和结构体（Struct）的职责，并获得用户批准后才能开始编写代码。
- 不使用蓝图节点（Blueprint Nodes）编写逻辑。但是，在配置资源或引用资源时，应使用蓝图（Blueprint），例如 InputAction、GameplayEffect。
- 定位代码时，优先使用概念（Concepts）、模块（Modules）、职责（Responsibilities）和符号名称（Symbol Names），而不是完全依赖容易发生变化的行号。
- 运行所有测试（All Tests）。
- 不允许存在重复代码（No Duplication）。
- 完整表达系统中的所有设计思想。
- 尽可能减少实体数量，例如类、方法、函数等。
- 使用有意义的命名，不添加额外的项目名称前缀或后缀，例如 Yan、Lyra。但 Server、Client 等必要标识除外。
- 尽早建立简单的抽象（Early Building of Simple Abstractions）。
- 在关键游戏状态变化、重要输入以及失败路径等位置添加充足的 UE_LOGF 日志，方便测试和问题诊断。

## 禁止事项（Prohibited Items）

- 严格禁止在代码中硬编码 ObjectPath。 C++ 模块导出约束（C++ Module Export Constraints）
- 在头文件中，统一在 *.generated.h 之后定义导出宏别名： #define UE_API <CURRENT_MODULE>_API
  声明时统一使用 UE_API，不要在每个声明中重复使用模块导出宏，并在文件末尾通过 #undef UE_API 取消定义。 例如： #define UE_API Yan_API

- 对于使用 MinimalAPI 的类，需要跨模块链接的方法必须显式导出。
- 同时检查 Server、Client、NetMulticast RPC 自动生成的 _Implementation 虚函数，不能因为 RPC 声明位于 private 区域就遗漏导出宏。
- 
### GameplayTag 约束（GameplayTag Constraints）
- 如果某个 Tag 名称高度特定于某个 GameFeature 游戏功能系统，则应在顶级分类（Top-level Category）下添加 GameFeature 插件或游戏功能名称作为前缀。 例如： Ability.GameFeaturePluginName.Shoot

## Gameplay 工作流程（Gameplay Workflow）

1. 理解需求（Understand the Requirements）。
2. 确定实现方式：判断哪些逻辑适合使用 AngelScript（AS）脚本实现，哪些应该使用 C++ 实现，哪些应该通过蓝图资源（Blueprint Assets）配置。
3. 编写代码：编写 C++ 代码和 AngelScript（AS）脚本。
4. 编译前准备：当需要编译 C++，且 Unreal Editor 正在运行时，优先保存必要的编辑器工作，然后关闭 Unreal Editor，再进行构建。
5. 通过 Rider 运行项目：
   - 正常情况下，使用 Rider MCP 的 get_run_configurations 和 execute_run_configuration，以 Run 模式运行项目的 Editor 配置（通常为 YanGame）。
   - 不要在常规工作流程中使用 Debug 模式。
   - 确保运行配置针对当前的 YanGame.uproject，构建目标为 YanGameEditor Win64 Development。
   - 如果构建失败，检查 Engine/Programs/UnrealBuildTool/Log.txt，筛选并分析错误，然后修复并重新运行配置。
   - 如果出现 AngelScript 错误，修复并保存脚本，以触发热重载（Hot Reloading）。
   - 如果修复需要修改 C++，优先关闭编辑器，然后重新运行 Rider 配置。
6. 使用 MCP 修改蓝图资源：
   - 使用 MCP 编辑 Blueprint Assets。
   - 对于复杂的 Gameplay 机制，应将其配置在独立的 ExperienceDefinition 中，便于单独测试。
   示例目录：
   Experiences/ExperienceDefinitions/NewExperienceName/
7. 实施后验证：
   - 完成修改后，运行相关测试，并在编辑器中验证实际行为。
   
## UE 编译与验证范围（UE Compilation and Verification Scope）

- C++ 修改：
  - 优先关闭 Unreal Editor，使用 Rider 的 Run 配置进行构建并重新启动编辑器。
  - 如果关闭编辑器不方便，可以在适当情况下使用 Live Coding。
- C++ 验证要求：
  - 必须针对当前的 YanGame.uproject，使用以下构建目标：
    YanGameEditor Win64 Development
  - 如果 Rider Run 配置不可用或不适合当前情况，则使用指定 Target 的 Engine/Build/BatchFiles/Build.bat 作为备用方案。
  - **禁止直接调用 Rider MCP 的 `build_solution_start`（不带 `--filesToRebuild`）进行整解决方案构建**：`YanGame.slnx` 中默认启用了大量引擎测试与工具工程（`AnimationWarpingRuntimeTests`、`ApplicationCoreInputTests`、`AutoRTFMTests` 等 60+ 目标），无参调用 `build_solution_start` 会编译全部启用目标并长时间占用 UBT 单实例锁，且 Rider MCP 没有取消构建工具。仅校验 C++ 编译且不启动编辑器时，直接使用 `E:/UnrealEngine6/Engine/Build/BatchFiles/Build.bat YanGameEditor Win64 Development -Project="E:/UnrealEngine/Projecties/YanGame/YanGame.uproject" -WaitMutex -FromMsBuild`；仅改少量文件时可显式传入 `--filesToRebuild`。
  
Unreal Engine MCP
在当前工作区的 .mcp.json 中，通过 unreal-mcp-proxy 使用官方 Unreal Engine MCP。

代理连接到项目编辑器的地址为： http://127.0.0.1:8010/mcp 并且能够在编辑器重启后自动重新连接。

- 遵循 unreal-mcp Skill，完成连接、项目 Skill 发现、安全检查和故障恢复。
- 在修改资源之前，确认 Endpoint 指向的是预期项目及其编辑器。
- 先发现工具，再调用工具：
  1. 使用 list_toolsets 列出工具集。
  2. 使用 describe_toolsets 获取工具集描述。
  3. 使用 describe_tools 获取当前已注册工具的名称和参数 Schema。
  4. 根据发现的结果，通过 call_tool 调用工具，并传入已发现的 toolset_name、tool_name 和 arguments。
  5. 如果不同 Engine 版本中的工具名称或参数发生变化，以实时获取的 Schema 为准。
- 修改后必须验证：
  - 写入资源或属性后，使用对应的读取工具重新读取，并验证受影响的资源或属性。
  - 不要仅凭写入操作返回成功就认定修改完成。
- 确认编辑器连接状态：
  - 代理已连接或工具目录已缓存，并不代表编辑器当前一定可访问。
  - 必须通过只读工具调用验证连接。
  - 如果调用失败，应检查编辑器状态、配置的 Endpoint、启动日志和代理连接。
  - 不要直接假设编辑器已关闭，也不要切换到无关的离线查询工具。
## 注释规范（Comment Standards）

- 代码中禁止省略大括号 {}。
- 注释应优先准确描述函数和变量的名称及作用。
- 遵循 UE 代码规范，使用专业、简洁的注释，主要使用中文，保留必要的技术术语。
- 对外公开的方法使用 /** */ 文档注释。
- 仅在类内部使用的方法使用 // 普通注释。
- 对重写自父类或接口的函数，使用以下标记：
  //~Begin ...Interface
  //~End ...Interface
- 如果没有明确的分类需求，则省略 Category = ""。
- 如果需要设置 Category，可以使用 Yan| 作为前缀。
- 禁止在代码注释中使用表示开发进度的词语，例如：
  - FIXED
  - Step
  - Week
  - Section
  - Phase
  - AC-x
- 禁止在代码注释中使用 AI 工具的名称，例如：
  - Codex
  - Claude
  - Grok
  - Gemini
- 不要直接将外部项目的实现细节、外部文档内容或外部 Skill 树结构提升为当前项目必须遵守的硬性约束。
- 不要在代码注释中添加故障排查说明、问题记录或临时解决方案。

## 行为规范

### 开发前

- 先看代码，再询问信息和需求，禁止直接开发
- 问完信息后设计方案，并等待人类确认后再开发
- 尽量采用强类型、面向对象设计，善用函数作为补充
- 遵守数据库设计规范
- 开发前，禁止运行全量测试，缩短开发时间

### 开发中

- 采用 TDD，先编写测试，再实现功能，保证模块可进行有效单元测试，单元测试要涉及到下一层依赖，更深层的可mock
- 完成模块开发后要进行真实环境测试，使用真实资源模拟真实用户测试
- 单文件超出2000 行了必须进行结构审查，如果存在架构问题则按职责、层次、领域边界合理拆分
- 密钥出现在私有的仓库中是可以的
- 及时删除无效代码，发现不符合原则或规范的代码顺手优化
- 新增功能时，约三分之一的改动用于基础架构、基础组件的升级、优化与改进(非引擎层)
- 修复 Bug 时禁止过度兜底，要定位根因，并用正确的逻辑解决问题
- 不编写只有单一调用、没有复用或抽象价值的私有 Helper FunctionLibrary 函数
- 开发中，不跑全量测试，缩短开发时间
- 保持代码始终可编译、可运行
- 文档保持精简，要保持索引和信息职责和单一信息，注意文档中多写索引和唯一信息，不能复述已经存在的逻辑，比如已有的代码逻辑，应该是指向相关的代码，而不是用文字将代码逻辑复述一遍，避免形成分叉，避免浪费上下文
- 产出保持：Stateless Deliverable（无状态交付）：每次修改时都保持产物是直接可交付的，不包含版本补丁说明，解释为何怎么修改等过程描述，产品和代码中，也不要包含修改说明（包括这条也不要出现）
- 主动同步信息，让用户能控制工程进展
- 对于常规、可逆的小决定，请自行做出合理假设并在结果中注明，直接一口气执行到验证完成为止；只有真正需要我拍板的关键事项，再停下来询问我。

## Perforce 操作注意事项

- 修改工程内受 Perforce 管控的只读文件（包括 `.rulesync/skills/` 下已有 skill、`rulesync.jsonc` 等）遇到 `Access is denied` 时，先执行 Perforce checkout（`edit`）再写入。
- 在 PowerShell 中**禁止**直接调用无扩展名的 `p4`：`C:\WINDOWS\system32\p4` 存在 0 字节占位文件会遮蔽真正的 `p4.exe` 并导致命令长时间挂起；必须显式调用 `p4.exe`（如 `& "E:\APP\WorkSpace\Perforce\p4.exe"` 或 `p4.exe`）。
- 为项目重新生成工程文件（`GenerateProjectFiles.bat`）前，需先在 Perforce 中签出只读的 `YanGame.slnx`、`Automation_YanGame.slnx` 与 `All-Verse.code-workspace`，否则 UBT 写文件会触发 `UnauthorizedAccessException`。
- 编辑 Perforce 中文件类型为 `unicode` 的源码（Windows 客户端默认为 CRLF）后，检查 `p4.exe diff -du`，若编辑工具写入了 LF 需还原为 CRLF 以避免整文件行尾 diff。

## UE6 引擎更新注意事项

- 同步 UE6 二进制依赖（`GitDependencies.exe`）前，若 `E:\UnrealEngine6\Engine\Plugins\Experimental\ModelContextProtocol\Extras\Proxy\Bin\Win64\unreal_mcp_proxy.exe` 正在运行且哈希有变化，可先将其同盘移动至 `E:\UnrealEngine6\Engine\Saved\unreal_mcp_proxy.exe.old`（不中断当前运行进程）再执行同步，避免文件占用失败。
- 更新 UE6 后若 `YanGameMover` 报 `ULayeredMoveLogic` 构造/析构 `LNK2019`，检查 `E:\UnrealEngine6\Engine\Plugins\Experimental\Mover\Source\Mover\Public\LayeredMoveBase.h` 是否仍未导出类符号；需要为 `class MOVER_API ULayeredMoveLogic` 添加类导出并移除类内成员上重复的 `UE_API` 宏。
- 在主关卡（含 `SM_SkySphere` / `SkyAtmosphere` / `Landscape`）中通过 `ULevelStreamingDynamic` 动态流送独立子空间（如领域展开内景）时，子空间包围天空球材质**禁止勾选 `bIsSky = true`**：`FSkyPassMeshProcessor` 在 `EMeshPass::SkyPass` 中关闭深度写入（`~DepthWrite`），会导致主世界的默认天空盒覆盖子空间天空，且下方穿透主世界地形与高度雾；应使用 `BlendMode = BLEND_Opaque`、`ShadingModel = MSM_Unlit`、`bIsSky = false`、`CastShadow = false` 以在 BasePass 正常写入深度并完全遮挡主世界场景。
- 在 UE6 中编写全屏压暗/黑影氛围类后处理材质（`MD_PostProcess`）时，**避免放在 `BL_SceneColorBeforeBloom`**：`PostProcessing.cpp` 在 `BeforeBloom` 之后才用降采样 `QuarterResSceneColor` 运行自动曝光（EyeAdaptation），导致强压暗画面会被自动曝光反向拉亮抵消；应放在 `BL_SceneColorAfterTonemapping`，在 `[0, 1]` Tonemap 后空间对普通场景做暗化与暗角，同时按高光/冷蓝特征保留自发光特效穿透。
- 调用 `UE::Geometry::FMeshPlaneCut::CutWithoutDelete` 时，参数 `TriLabels`（`TDynamicMeshScalarTriangleAttribute<int32>*`）**不可传 `nullptr`**，否则会触发 `MeshPlaneCut.cpp:231` 的 `ensure(TriLabels)` 断言；即便不读取侧别标签也应挂载临时属性并在切割后移除。
- 通过 `EditorToolset.ObjectToolset.SetProperties` 配置 Deferred Decal 材质时，`UMaterial::DecalBlendMode` 未暴露给编辑器反射写入；仅设置 `MaterialDomain = MD_DeferredDecal` 与 `BlendMode = BLEND_Translucent` 即可默认生效 `DBM_Translucent`。
- UE6 `ProjectedDecal`（见 `DecalShading.ush`：`SwizzlePos = DecalVector.zyx; DecalUVs = SwizzlePos.xy;`）中，Decal 局部 **X 轴**为投射深度、局部 **Z 轴**对应 `UV.x`、局部 **Y 轴**对应 `UV.y`；当材质以 `UV.x` 作为长条形贴花主轴时，必须用 `FRotationMatrix::MakeFromXZ(-SurfaceNormal, LengthAxis)` 并设置 `DecalSize = FVector(HalfDepth, HalfWidth, HalfLength)`，切勿把长度轴错放到 Y 轴导致贴花旋转 90 度。
- 更新 UE6 后若开启物理预测回滚（`bEnablePhysicsPrediction=True` + `bRewindDataOptimization=true`）并在流送关卡中使用带锚定（`SetAnchoredByTransformedBox` / `Kinematic`）的 `UGeometryCollectionComponent` 时触发 `Assertion failed: ItemIndex < SolverBodies.Num() [SolverBodyContainer.cpp:143]`，检查以下三处 UE6 Chaos 修复是否仍在：
  1. `E:\UnrealEngine6\Engine\Source\Runtime\Experimental\Chaos\Private\RewindData.cpp`（`FRewindData::CacheDirtyParticleData`）：`bCachePreFromPost` 缓存 `Latest.MassProps` 时必须按 `Particle.PreObjectState()` 与 `Particle.ObjectState()` 的动态/非动态切换还原 `InvM`/`InvI`，防止刚锚定转 `Kinematic` 的粒子把 `{ObjectState=Dynamic, InvM=0}` 写入历史；
  2. `E:\UnrealEngine6\Engine\Source\Runtime\Experimental\Chaos\Private\PhysicsProxy\GeometryCollectionPhysicsProxy.cpp`（`PopulateSimulatedParticle` 与 `SetSleepingState`）：写入初始 `ObjectState` 后同步 `Handle->SetPreObjectStateLowLevel(Handle->ObjectState())`；
  3. `E:\UnrealEngine6\Engine\Source\Runtime\Experimental\Chaos\Private\Chaos\Evolution\SolverBodyContainer.cpp`（`FSolverBodyContainer::FindOrAdd`）：与 `ScatterOutput` 对齐，仅在 `InParticle->IsDynamic() && !InParticle->IsSleeping() && (InParticle->InvM() > FSolverBody::ZeroMassThreshold())` 时写入 `SolverBodyIndex` cookie。
- 大规模常驻 `AGeometryCollectionActor` 场景中，组件默认应设置 `ObjectType = EObjectStateTypeEnum::Chaos_Object_Sleeping` 与 `BodyInstance.bStartAwake = false`（并在 `PreRegisterAllComponents()` 兜底覆写已序列化实例），避免入场瞬间数百个未锚定几何体同时唤醒求解导致数秒卡顿；另含半透明/非不透明材质槽的 `UGeometryCollection` 必须关闭 `bEnableNanite` 以避免 `Invalid material used on Nanite geometry collection` 警告。
- 在 `UnrealEditor-Cmd.exe` 命令行使用 `-ExecCmds="..."` 传递多条控制台命令时，必须用**英文逗号 `,`** 分隔（仅 `Automation ...;Quit` 内部使用分号），普通 CVar 若用分号分隔会被忽略。
- UE6 `UGeometryCollectionComponent::SetRestCollection(Asset, true)`（`GeometryCollectionComponent.cpp`）先调用 `RecreatePhysicsState()` 再调用 `ApplyAssetDefaults()`，且编辑器脚本直接写 `rest_collection` 属性不会同步 `DamageThreshold`（默认停留在 `[500000, 50000, 5000]`）；自定义 `AGeometryCollectionActor` 应在 `PreRegisterAllComponents()` 与 `BeginPlay()` 中显式调用 `ApplyAssetDefaults()` 并在已建代理时同步 `SetDamageModel` / `SetDamageThreshold` / `SetDamagePropagationData`。
- UE6 `FGeometryCollectionPhysicsProxy::SetAnchoredByTransformedBox_External` 在 `bAnchored = true` 时仅设 `IsAnchored(true)` 而不把叶粒子自身切换为 `Kinematic`，且 `UpdateKinematicProperties` 仅处理有子节点的父集群；当单块锚定叶粒子（如细树桩）独立解绑时会继续按 `Dynamic` 坠落，需在锚定后于物理线程将 `IsAnchored()` 粒子同步设为 `EObjectStateType::Kinematic`（含 `SetPreObjectStateLowLevel`）。
- Chaos `FieldParameterUpdateCallback` 在 `Clustering.AdvanceClustering()` 之前运行，同帧下发 `Field_LinearVelocity`（`Field_Filter_Dynamic`）会跳过所有尚未解绑的 `Kinematic`/`Sleeping` 集群，且全局 `Field_ExternalClusterStrain` 不会避开 `IsAnchored()` 碎块；定向切割应在物理线程通过 `EnqueueCommandImmediate` 对命中的 `FGeometryCollectionPhysicsProxy` 遍历活跃顶层集群（沿 `Parent()` 上溯以覆盖递归切出的内部集群，`GetUnorderedParticles_Internal()` 仅返回初始资产粒子），使用 `FRigidClustering::RemoveFilteredNodeConnections` 仅切断跨过有界切面的单面连接边（切勿额外剥离切缝层碎块，否则会切断碎块上下两道连接形成碎屑夹层；若 3D Voronoi 切面产生 $>2$ 岛且出现无同侧邻居的孤立 1 块非锚定凸粒，仅还原其到单一最大相邻多碎块岛的候选边即可避免零散边角碎粒且绝不桥接主岛或将锚定块并入动态岛），仅当残余连通岛数增加时调用 `CreateChildrenGeometry_Internal` + `HandleConnectivityOnReleaseClusterParticle(..., true)` + `Chaos::UpdateKinematicProperties` + `SetPreObjectStateLowLevel` + `DisableCluster` 干净分裂整块集群（若需同步 `InternalStrain` 须调用 `RigidClustering.SetInternalStrain` 而非私有成员 `Handle->SetInternalStrains`），并经 `FFastArraySerializer` 复制断边集合以驱动客户端复现一致的内部集群拓扑。针对 3D Voronoi 零间隙纯单面断边后的齿面燕尾榫互锁，应通过 `Chaos::TSimCallbackObject`（`ESimCallbackOptions::ContactModification`，以 `Chaos::FUniqueIdx` 无序对建表避免原始粒子指针悬空）在刚分裂的兄弟集群对之间提供短暂无摩擦切面滑离辅助：禁用侧向/倒钩接触点，将承托接触法线对齐至数学切面法线并关闭摩擦，同时钳制齿面穿插的 `TargetPhi` 防止上弹，兼顾横斩不穿模与丝滑滑离。
- UE6 `Chaos::TSimCallbackObject` 若仅订阅 `ESimCallbackOptions::ContactModification` 而未订阅 `ESimCallbackOptions::Presimulate`，`FPBDRigidsSolver` 仅会在注册帧的 `PostInitialize_Internal` 调用一次 `SetSimAndDeltaTime_Internal`，后续物理步中 `GetSimTime_Internal()` 与 `GetDeltaTime_Internal()` 会永久停留在注册帧；在 `OnContactModification_Internal` 中判断时间窗口或计算步长时必须改读 `GetSolver()->GetSolverTime()` 与 `GetSolver()->GetLastDt()`。
- UE6 `UGeometryCollection` 若同时开启 `bRemoveOnMaxSleep = true` 与 `bAutomaticCrumblePartialClusters = true`（UE 默认值），`UGeometryCollectionComponent::IncrementSleepTimer`（`GeometryCollectionComponent.cpp:6764-6783`）因根节点 `MaxSleepTime >= 0`（`IsRemovalActive` 恒为 `true`）会**完全不等待休眠**，在动态内部集群生成后的下一帧直接调用 `BreakClusters_External` 彻底崩碎整块；需将 `GC_*` 资产的 `bAutomaticCrumblePartialClusters` 设为 `false`，并关闭 `DamagePropagationData.bEnabled` 防止剩余应力沿连接边连锁爆碎整栋建筑。
- UE6 `FGeometryCollectionPhysicsProxy::SetAnchoredByTransformedBox_External`（`GeometryCollectionPhysicsProxy.cpp:2701`）内部将传入的 `FTransform` 转为无缩放的 `Chaos::FRigidTransform3` 从而丢弃 `Scale3D`；对带缩放的 `UGeometryCollectionComponent` 施加盒体锚定时，必须先将 `LocalBox` 按组件 `Scale3D` 预缩放并传入无缩放的刚体世界变换。此外，非均匀缩放的 `AGeometryCollectionActor` 在动态内部集群旋转时会因 `BufferGameState` 合成刚体旋转与组件非均匀缩放而导致同一未断裂集群内碎块间撕开大缝隙，缩放 Chaos 破坏体应统一使用等比缩放（Uniform Scale）。
- UE6 静态网格编辑数据与反射头文件迁移：`UStaticMesh::GetMeshDescription` / `CommitMeshDescription` 已迁至 `FStaticMeshEditorData`（`#include "StaticMeshEditorData.h"`，通过 `StaticMesh->GetPartial<FStaticMeshEditorData>()` 访问，需依赖 `RenderAssets` 模块）；`FMeshDescription::GetPolygonVertexInstances` 已弃用，应改用 `GetPolygonPerimeterVertexInstances`；`FPrimitiveInstanceId` 声明位于 `#include "InstanceDataTypes.h"`；`EMaterialDomain`（如 `MD_Surface`）位于 `#include "MaterialDomain.h"`；`UGeometryCollectionComponent::bUseRootProxyForNavigation` 为 `protected`，需通过 `SetUseRootProxyForNavigation(bool)` 设置。
- `FGeometryCollection` 通过 `AddExternalAttribute` 将其内部 `TManagedArray` 成员指针直接绑定在自身对象地址上；**严禁**将局部栈/堆 `FGeometryCollection` 直接强转或 `MoveTemp` 赋值给 `FManagedArrayCollection`，否则原对象析构后外部属性指针悬空导致崩溃。正确做法是先 `OutCollection.Reset()` 再调用 `SourceGC.CopyTo(&OutCollection)` 深拷贝为自持有属性。
- UE6 `FDynamicMesh3` / `PlanarCut`（见 `VectorUtil.h`）在左手坐标系下按 `Cross(V2 - V0, V1 - V0)` 定义三角面外法线（外部视角顺时针绕序）；在自动化测试或程序化网格中构造待 `PlanarCut` / Voronoi 切割的封闭几何体时若绕序反置，布尔切割将无法生成闭合 `Internal` 断面导致内部材质槽为空。
- 在 UE6 自动化测试中创建独立 `UWorld` 并调用 `World->Tick()` 时，必须通过 `GEngine->CreateNewWorldContext(EWorldType::Game)` 绑定 `FWorldContext`（并在结束时 `DestroyChaosSlashTestWorld` + `GEngine->DestroyWorldContext(World)`），否则 `UWorld::Tick()` 内部检查 `IsInSeamlessTravel()` 会触发 `HandleInvalidWorldContext()` 断言崩溃。
- 在 UE6 中通过 `NiagaraEditApiSubsystem`（`code_modules.create_scratch_module`）为 GPU Niagara 系统编写采样世界 `UPhysicsFieldComponent` 的 Scratch Pad USL 模块时：`UNiagaraDataInterfacePhysicsField` 输入参数不可提供默认值（由栈绑定 `User.*` DI 变量），函数签名为 `PhysicsField.EvalPhysicsVectorField(WorldPos, 1, FieldVelocity)`（`EFieldVectorType::Vector_LinearVelocity == 1`）；且在向 `ParticleUpdate` 追加 `Collision` 或自定义力模块后，务必通过 `GetStackIssues` / `ApplyStackIssueFix` 确保位于 `SolveForcesAndVelocity` 之前，并调用 `compilation.compile` + `compilation.validate` 检查 GPU HLSL 编译与粒子生成状态。
- UE6 运行时派发 GPU `UNiagaraSystem`（`SimTarget = GPUComputeSim`）时，**禁止**在调用 `UNiagaraComponent::SetAsset(System)` 之前用 `System->IsValid()` 提前拦截：`FVersionedNiagaraEmitterData::IsValidInternal()`（`NiagaraEmitter.cpp:1677`）在 `GPUComputeScript` 尚未触发首次编译请求前满足 `!IsScriptCompilationPending(true) && !DidScriptCompilationSucceed(true)`，会导致冷加载资产永远返回 `false` 并死锁跳过 `SetAsset`；应仅用 `::IsValid(System)` 检查 `UObject` 有效性并交由组件触发加载与激活。此外，在实体切缝/表面内生成的 GPU Distance Field 碰撞粒子必须关闭 `Collision` 模块的 `Kill Particles Lodged Within Meshes` 并将 `Radius Calculation Type` 设为 `Mesh`（配合真实 `Mesh Dimensions`），否则静态几何体的 Distance Field 会在首帧秒杀刚出生的碎屑；同时大量高速移动的 GPU Mesh 碎屑应关闭 `bCastShadows` 以防每帧失效大量 VSM 动态阴影页导致帧率骤降。
- UE6 插件模块中禁用 Chaos `FPBDRigidClusteredParticleHandle` 粒子或内部集群时，`FRigidClustering::DisableParticle` 未带 `CHAOS_API` 导出（链接时报 `LNK2019`），应使用导出的 `FRigidClustering::DisableCluster(Handle)` 配合 `Evolution->DisableParticleWithRemovalEvent(Handle)` 与 `Particles.MarkTransientDirtyParticle(Handle)`；且访问 `FGeometryDynamicCollection`（定义于 `GeometryCollectionProxyData.h`）变换数量应调用公开 `GetNumTransforms()` 而非私有成员 `Transform`。
- UE6 Chaos `GeometryCollection` 脱离自由残骸做“仅静态表面碰撞 + 不阻挡角色与同类碎块 + 保留射线补刀”时，必须在物理线程与 GameThread 双端更新 `FPerShapeData::SetShapeFilterData`（使用 `Chaos::Filter::FShapeFilterBuilder` 将 `BlockChannels` 设为 `(1ULL << ECC_WorldStatic) | (1ULL << ECC_Visibility)`、`OverlapChannels = 0`）：物理线程更新内部集群及子叶后调用 `Evolution->DirtyParticle` + `InvalidateParticle` 刷新宽相与旧 MidPhase，GameThread 更新对应 `GTParticles`（注意首次破碎可能延迟到 `PullFromPhysicsState -> CreateChildrenGeometry_External` 才生成叶形状，须在清理 Tick 中补刷至就绪）。此外，`FGeometryCollectionPhysicsProxy::BufferPhysicsResults_Internal` 会将 `InternalCluster` 子叶的 `VelocityData` 显式归零，GameThread 判定大块落地稳态须按固定采样窗（如 `0.15s`）对 `GTParticle->GetX()/GetR()` 做位姿差分，避免高帧率空物理帧误判空中停稳；而在无头自动化测试中构造独立 `UWorld` 验证 Chaos PT→GT 同步与 `GTParticles` 场景查询时，仅调用 `Solver->AdvanceAndDispatch_External` 不会触发 `SyncBodies / PullFromPhysicsState / ExternalAcceleration` 更新，必须按 `PhysScene->SetUpForFrame` → `StartFrame` → `WaitPhysScenes` → `WaitOnPendingTasks_External` → `EndFrame` 完整步进，否则根节点 `GTParticle` 永不禁用且叶位姿冻结。
- UE6 Chaos 物理线程通过 `TSimCallbackObject` 对动态 `FPBDRigidClusteredParticleHandle` 做局部时间暂停/慢动作（临时设置 `SetGravityEnabled(false)`、清零 `LinearEtherDrag`/`AngularEtherDrag` 与 `SleepThresholdMultiplier`）期间，若对该动态父集群再次执行 `FRigidClustering::HandleConnectivityOnReleaseClusterParticle(ClusterParent, true)` 二次分裂，新生成的内部子集群会继承父集群临时修改后的 `ControlFlags`（含 `bGravityEnabled = false`），导致解除慢动作后子集群永久失重。必须在调用 `HandleConnectivityOnReleaseClusterParticle` 之前先将父集群还原为原始重力、阻尼与入睡倍率，并将父集群存档的逻辑真实速度叠加新冲量后传给新子集群。
- UE6 GameplayCameras 使用注意事项：
  1. `FPersistentBlendStackCameraNodeEvaluator::InternalUpdate`（`Global` / `Visual` 修饰器层）中，若处于 `BlendOut` 阶段的修饰器 Rig 所属 `FCameraEvaluationContext` 被销毁（例如对 `bRunStandaloneCameraSystem = false` 的托管 `UGameplayCameraComponent` 强行调用 `Deactivate()`），该条目会被 `FreezeEntry` 冻结并走 `else` 分支每帧无条件执行 `OutResult.OverrideAll(CurResult)` 且永不移除，导致镜头永久锁死在旧角色位姿。切换 ViewTarget 离开角色时，旧角色的 `Global`/`Visual` 修饰器必须以 `bImmediately = true` 立即移除，且不得对托管模式 `UGameplayCameraComponent` 调用 `Deactivate()`；
  2. `AGameplayCamerasPlayerCameraManager::SetViewTarget` 为无 `UGameplayCameraComponent` 的传统 Actor（如仅挂 `UCameraComponent` 的角色）创建 `FActorCameraEvaluationContext` 时不会设置 `InitialResult.bIsValid = true`，会持续触发 `Camera rig 'CameraRigAsset_0' may experience a hitch because its initial result isn't valid` 警告；
  3. 插件模块中 `FCameraEvaluationContextStack::GetActiveContext()` 未带 `GAMEPLAYCAMERAS_API` 导出（链接时报 `LNK2019`），应改用头文件内联模板 `FindContextByPredicate` 遍历获取栈顶活跃上下文。
