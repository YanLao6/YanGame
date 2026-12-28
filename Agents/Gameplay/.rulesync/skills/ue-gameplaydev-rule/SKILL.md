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