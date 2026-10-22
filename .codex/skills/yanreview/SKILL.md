---
name: yanreview
description: "审查 YanGame 的 Perforce changelist（default、pending、shelved 或 submitted）。检查需求符合性、项目规范与现有能力复用；涉及 Mover 时检查游戏帧与模拟帧差异、防作弊和耦合度，涉及 GAS 时检查防作弊和耦合度。用于 /yanreview 或明确的 CL 审查请求。"
type: workflow
tags: [yangame, review, perforce, mover, gas]
requires: []
---

# YanReview

从 Perforce 确定变更集合并审查，默认只读。审查与修复分离，输出发现与建议；不执行签出、reconcile、同步、提交或玩法修改。保持既有 `/review` 独立。

## 输入与范围

- `/yanreview`：列出当前工作区非空的 pending CL（包括 default）。只有一个时选它；多个时询问选择；没有时报告空范围，不自动审查最近提交。
- `/yanreview default`：当前工作区 default CL 的实时内容。
- `/yanreview <CL>`：查询 CL 状态；pending 默认审查其工作区内容，submitted 审查提交快照。
- `/yanreview <CL> shelved`：只审查该 shelf 快照。其他工作区的 pending CL 若无法读取其工作区内容，说明限制并询问是否使用可用的 shelf，不能静默替换。
- 可附需求文档路径。没有文档时使用用户明确的需求；仍缺失则将需求符合性标为未评估，继续正确性与规范审查。

变更文件与基线只能由 Perforce 返回的 CL 信息确定。允许读取契约、未改动的调用方、资产引用和引擎实现作为上下文，但它们不成为新的审查范围；未加入 CL 的文件或其他 CL 的改动不能混入目标 diff。对于外部工作区或历史快照，不把当前本地文件当作目标版本。

## 获取 Perforce 内容

连接配置遵循项目 `AGENTS.md`：从 `.p4config` 与 UE SourceControlSettings 获取参数，使用 `C:\Program Files\Perforce\p4.exe` 的绝对路径，必要时显式传入 `-p`、`-u`、`-c`。下表省略连接参数；先查看本机 `p4 help` 确认选项，不能调用 Git 取 diff。

| 情况 | 文件集合与差异 | 完整内容与基线 |
|---|---|---|
| 发现 pending CL | `p4 changes -s pending -u <user> -c <client>`，另用 `p4 opened -c default` 查询 default | 排除空 CL，记录所属 client |
| default / 当前工作区 pending | 编号 CL 先 `p4 change -o <CL>`；`p4 -ztag opened -c <CL或default>` 获取目标文件；仅对这些文件执行 `p4 diff -du <明确的文件列表>` | 用 `p4 where` 映射本地文件；目标读当前工作区，基线读 opened 返回的准确 depot revision（`p4 print -q <depot>#<rev>`），不要用 head 替代 |
| shelved | `p4 describe -s -S <CL>`；`p4 describe -S -du -a <CL>` | 目标用 `p4 print -q <depot>@=<CL>`；基线遵循 shelf diff 返回的 revision，不使用本地同名文件 |
| submitted | `p4 describe -s <CL>`；`p4 describe -du -a <CL>` | 目标读 describe 列出的准确 revision；既有文件基线为该 revision 的前一 revision，新增无基线；删除读取删除前版本 |

- pending 的 `p4 describe` 不提供工作区 diff；`p4 diff` 没有按 CL 筛选的选项，不能省略文件列表而把所有打开文件混入。
- 新增文件读完整内容，删除文件读基线，`move/add` 与 `move/delete` 成对核实；无内容变化的签出不报告为逻辑变更。核实 integrate/branch 的实际 revision 和 unresolved 状态，无法还原时标为未覆盖。
- shelved/submitted 的新增文件需要 `describe -a` 或准确 revision 的 `print`，不能因为普通 diff 未显示内容而跳过。
- 对历史 submitted 上下文，按 `@<CL>` 读取当时存在的版本；对 shelf 上下文使用 shelf 涉及文件及其基线，说明未 shelve 依赖的不确定性；pending 上下文若含其他 CL 的改动，区分工作区组合行为与目标 CL 的行为。
- `.uasset` / `.umap` 不能按文本 diff 推断内容。按现有 Monolith 工作流检查对应版本的资产与引用；当前编辑器资产不能证明历史或 shelf 的内容。无法检查时明确列出资产及未覆盖影响。
- 开始记录 CL、来源类型、client、文件操作与 revision；结束复查文件集合，pending 目标文件同时比较前后内容摘要（含新增文件），shelf 复查 revision/digest。源内容变化时标明报告对应的快照并重读受影响部分。
- 连接失败时说明已尝试的配置及命令。不能据此断言 UE/P4V 离线，也不能退回 Git 或全目录扫描来猜 CL。

## 审查流程

1. 读取适用的 `AGENTS.md`、项目文档索引及可用的 `.agents/ue-project-context.md`，按业务概念、符号和同义词查找相关契约。按需加载领域 skill；只有硬性依赖放在 `requires`，不递归加载所有参考文档。
2. 阅读目标 diff、完整函数和调用方，对照需求与验收条件。检查新增逻辑能否直接复用现有接口，是否出现重复业务规则、状态或职责越界。没有找到时说明检索范围，不能断言项目不存在该能力。
3. 根据职责加载专项 reference；Ability 与 Mover 的交界改动同时加载两者，并沿同一输入到权威结果的路径检查，合并重复发现。

| 变更涉及 | 按需读取 |
|---|---|
| Mover 输入、模式、Transition、LayeredMove、跨线程或回滚 | [Mover 审查](references/mover-review.md) |
| GAS Ability、ASC、GE、Attribute、TargetData、能力授予或 gate | [GAS 审查](references/gas-review.md) |

4. 对每个候选问题追踪触发条件、调用路径、已有校验与失败影响。区分本次引入、因本次改动可达的既有问题与无关既有问题；后者仅在相关时单独提示。规范违规必须引用本地契约，外部示例不作为项目硬规则。
5. 复核后只把有明确证据的问题列入发现；运行时尚未复现的候选问题列入“待验证”，说明缺少的验证。正确性、防作弊问题不能只以“缺少测试”代替；不凭模型自报的置信分数确认漏洞。
6. 选择必要的只读检查或现有验证。脚本重载、PIE、帧率/网络设置修改等有状态的操作先遵循当前授权范围；不在只读审查中默认执行。验证需求引用 `ue-testing-debugging`，纯 AngelScript 不默认启动 C++ 构建；必要的 C++ 构建指定 `YanGameEditor Win64 Development` 和当前 `YanGame.uproject`。

## 报告

先列发现，按实际影响排序：严重（崩溃、权威状态可被操纵、关键流程失效）、重要（条件性错误、确定性破坏、明确职责冲突）、一般（有依据且影响有限的规范问题）。耦合度问题必须指出具体依赖、受影响生命周期或扩展路径，不以个人风格偏好定性。

每条发现包含：

- 定位：文件路径、类/函数/符号；行号可辅助导航，不作为 Spec 或规则依据。
- 触发条件、错误路径与实际影响。
- 代码证据、适用的需求或契约，以及核实过的已有防护。
- 建议：优先指出可复用的项目接口；说明建议的验证方法。
- 验证状态：静态证据、实际复现或待验证，不能把未运行的命令写成通过。

最后列审查 CL/快照、需求与规范覆盖情况、相关专项、验证命令及结果、未覆盖范围。没有发现时写“在上述范围内未发现可确认的问题”，不等同于运行验证通过。输出使用简体中文。
