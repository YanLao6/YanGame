# Epic 编码规范摘要

核对日期：2026-11-01。页面显示 UE 5.8。以下为选用规则的提炼，不是官方全文，也不是自动修复许可。

## 官方来源

- [Epic C++ Coding Standard](https://dev.epicgames.com/documentation/en-us/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)：命名、注释、格式与语言习惯。
- [Include What You Use](https://dev.epicgames.com/documentation/en-us/unreal-engine/include-what-you-use-iwyu-for-unreal-engine-programming)：头文件自足、对应头文件与 PCH 约定。

## 常用检查项

以下条目来自 Coding Standard 对应章节。仅检查当前任务涉及的部分；涉及符号或语义的调整交由开发任务处理。

- **Code Formatting / Braces / If - Else**：块花括号另起一行，单条语句也保留；`else if` 与 `if` 对齐。
- **Tabs and Indenting**：块缩进使用 Tab，显示宽度为 4；对齐可用空格。官方同样要求 UE C# 使用 Tab。
- **Naming Conventions**：名称清楚，使用 PascalCase；类型按类别采用 `U/A/F/S/I/T/E` 等前缀，布尔变量用 `b`。C# 不套类型前缀；不能把所有类型一律改为 `F`。
- **Comments**：解释意图，公开声明集中记录调用者需要的信息，必要时注明单位、范围和返回语义；不重复实现说明。
- **Const Correctness**：检查只读意图是否表达准确；值返回的顶层 `const` 与返回只读引用不同。移动参数等例外需保留。
- **Auto / Nullptr**：通常显式写类型；lambda、冗长迭代器及难以表达的模板类型有例外。空指针通常用 `nullptr`。
- **Switch Statements**：检查 `default` 与非空 case 的退出或明确贯穿意图；缺失时报告，不凭格式任务补逻辑。

## 头文件组织

以下依据 IWYU 页面：头文件直接包含编译所需依赖，`.cpp` 优先包含其对应头文件，不显式包含 PCH，避免单体 `Engine.h` / `UnrealEd.h`。`Engine/Engine.h` 与单体 `Engine.h` 不同，不能按名称片段误删。游戏模块是否启用 IWYU 要读当前 Build.cs，不能假定已经启用。

IWYU 页面建议用禁用 Unity 与 PCH 的编译核验头文件依赖；这属于额外构建验证，须符合当前授权和项目构建约定，不因格式检查直接改 Build.cs。

## 项目补充与边界

- UHT 头文件的 `*.generated.h` 保持为最后一个 include；这是 UE 反射结构约束，不能被一般 include 排序破坏，不将其冒充上述 IWYU 页面的原文条目。
- Gameplay 目录当前另有中文注释、Override 分组、`UE_API` 别名等规则。检查该目录时读取其最新 `AGENTS.md`；这些是局部项目约定，不能标成 Epic 官方要求或自动推广全工程。
- 行宽、指针对齐、成员排序、版权头内容和自动格式器选项以适用配置或明确要求为准；不从零散示例推导硬规则。
- 官方标准还包含 API 设计、可移植性等内容。需要超出此摘要的检查时回到官方对应章节，不把性能优化或架构重构当成格式修复。
