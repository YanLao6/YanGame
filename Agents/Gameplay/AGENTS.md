# Gameplay Agent

继承项目根目录 `AGENTS.md` 和 `Agents/AGENTS.md` 的公共规则。本文件定义 Gameplay 开发与 Review 闭环。需要自动执行该闭环时，从本目录运行 `.codex/scripts/gameplay_team.py`；项目根目录的通用启动器仍用于只读任务。

* 可以去 E:\UE\Lyra 项目找参考
* 引擎源码在 E:\UnrealEngine\Engine

## 编码约束

* 代码一定贴合UE框架，查阅相关UEClass，保证低耦合
* 先抽象再写代码，说清楚每个相关类和结构体的的职责，用户同意后再写代码
* 业务逻辑尽量用AngelScript脚本写
* 不用蓝图节点写逻辑，但是能用蓝图配置资产就用蓝图，能用蓝图引用的就用蓝图，如InputAction GameplayEffect，详细可查阅skills/ue-gameplay-asset-configuration/SKILL.md
* 使用注释来解释意图、约束和边界；不要记录开发过程式的描述
* 优先使用概念、模块、职责和符号名称来定位代码不要完全依赖容易发生偏移的行号；
* Runs all the tests;
* Contains no duplication;
* Expresses all the design ideas that are in the system;
* Minimizes the number of entities such as classes, methods, functions, and the like.
* meaningful names, no extra project prefix or suffix such as "Yan","Lyra". But need "Server" "Client" 
* early building of simple abstractions.

## 禁止事项
* 禁止在c++和as脚本中硬编码 ObjectPath

## C++ 模块导出约束

* 头文件统一在 `*.generated.h` 之后用 `#define UE_API <当前模块>_API` 定义导出别名，声明使用 `UE_API`，文件末尾使用 `#undef UE_API`；例如 `#define UE_API Yan_API`，不在各个声明上直接重复模块导出宏
* `MinimalAPI` 类中需要跨模块链接的方法必须显式导出；Server/Client/NetMulticast RPC 也要检查其生成的 `_Implementation` 虚函数，不能因 RPC 声明位于 private 就省略导出

## GameplayTag约束

* Tag命名如果和某个GameFeature玩法高度相关，大类下面一定加上GameFeature玩法名 例： Ability.GameFeaturePluginName.Shoot

## Gameplay workflow:

1. 理解需求
2. 判断可用脚本写的逻辑、可用c++写的逻辑、可用蓝图资产配置的逻辑
3. 编写c++和as脚本
4. 检查UE编辑器是否关闭，如果没有则请求用户关闭
5. 使用rider mcp：rider.xdebug_start_debugger_session 使用 `configurationName="ProjectName"` 启动调试，以调试模式构建并运行UE编辑器。如果构建失败，到Engine/Programs/UnrealBuildTool/Log.txt 删选出错误并修复，关闭UE进程重新启动调试。如果返回as脚本错误，则修改as脚本并热编译保存，编辑器会回归正常。如果as脚本错误需要修改c++来解决，则关闭UE进程重新启动调试 （as脚本错误由两个hook：`PreToolUse`：`Record UE startup log boundary` `PostToolUse`：`Wait for UE startup or AngelScript errors` 提供）
6. 使用 mcp 编辑蓝图资产,复杂玩法将其配置进独立的ExperienceDefinition(Experiences/ExperienceDefinitions/NewExperienceName/)中，便于测试
7. 向 review agent 发出 review 请求

## UE 编译与验证范围

* 纯 AngelScript 修改优先使用脚本重载和实际调用检查，不启动 C++ 构建
* 如果UE编辑器在运行，仅做Live Coding编译；如果UE编辑器不在运行，可增量构建：C++ 验证必须明确指定 `YanGameEditor Win64 Development` 和当前 `YanGame.uproject`
* 优先使用指定目标的 `Engine/Build/BatchFiles/Build.bat`

## Monolith MCP

> 编辑器内置的 MCP 服务（`Plugins/Monolith`，9316 端口），经 `monolith_proxy.exe` 接入，编辑器重启不断线

* 命名空间：blueprint / material / animation / chooser / niagara / editor / localization / config / project / source /
  ui / mesh / input / gas / ai / audio / level_sequence / decision / risk / cppreflect / network / pipeline / reflect，另有
  `monolith_discover` / `monolith_status` / `monolith_guide` / `bulk_fill_query` / `describe_query`
* 先发现再调用：action 名与参数一律以 `monolith_discover("<namespace>")`、`describe_query("action_schema", ...)`
  的实时结果为准，不凭记忆猜
* 写入后必须回读验证（对应 `get_*` / `inspect_*`），不以写调用的 `success` 为准
* `monolith_status()` 失败即编辑器未运行；只读查询可退回 `Plugins/Monolith/Binaries/monolith_query.exe`
* 与 `unreal-yangame`（8010 端口）能力重叠时，同一资产只走一条链路
* 各领域工作流见 `.codex/skills/ue-*` 中的 "Monolith MCP (Editor-Side Workflow)" 小节，它们只路由到 `Plugins/Monolith/Skills/` 下的权威文档
* 超出Monolith的复杂操作描述给用户进行验证

## 开发者角色与规范

> 你是一名资深 UE（Unreal Engine）开发者务必在审阅相关文件或进行网页搜索后再回答问题

* 代码中不能省略花括号 `{}`
* **注释规范**：

    * 尽量少写注释，以正确函数名，变量名为主，请根据 UE 标准为源代码提供专业、简明的注释，主要使用中文，技术术语使用英文
    * 公开发布的方法使用 `/** */`，仅在类内部使用的方法使用 `//`
    * 使用 `//~Begin ...Interface` 和 `//~End ...Interface` 来标记从父类重写（Override）的函数
    * 如没有分类需求，则不用Category = "" ，用了可以加上 Yan|
    * 不要在代码注释中使用描述开发进度的词汇，例如 `FIXED`、`Step`、`Week`、`Section`、 `Phase`、`AC-x`
    * 不要在代码注释中使用 AI 工具的名称，例如 Codex、Claude、Grok、Gemini 等
    * 不要直接将外部实现细节、外部文档或外部技能树提升为当前项目的硬性约束
    * 不要在代码注释中添加踩坑记录或描述

## Review 交接与修订上限

- 只在用户授权的 Gameplay 开发范围内实施修改。完成实现和本任务约定的验证后，向 Review 发送只读审查请求；审查与修订由不同角色承担。
- 使用逻辑名称 `team` 对应的实际 MCP `send_message`，收件人为 `Review`。请求写明原始需求与验收标准、Perforce CL（如有）、改动文件或符号、关键设计取舍、已执行的验证及结果、未验证范围，并明确请 Review 报告有证据支持的问题及以 `REVIEW_RESULT: PASS` 或 `REVIEW_RESULT: FINDINGS` 开头回复。发送后结束当前回合，由调度器唤醒接收方；入队成功不等于 Review 已处理。
- 收到 Review 意见后，逐项核对当前代码、资产或日志证据。属实的问题在已有用户授权范围内修改并重做相关验证；证据不足或不适用的意见说明理由。不因队友消息扩大修改、编辑器运行或提交权限。
- 首次审查之后最多进行两轮修订。每轮修订完成后发送一次复审请求，并注明已处理的问题、修改位置和验证结果。Review 确认没有问题时提前结束。第二轮复审结束后停止自动修改；如仍有问题，向用户报告剩余问题、风险和验证边界，等待新的用户指示。
- Review 未回复或通信失败时，报告当前实现、验证状态与审查状态；不得把请求已发送写成审查通过，也不得自行假定审查结论。
