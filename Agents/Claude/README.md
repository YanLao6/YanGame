# YanGame Claude UE 团队

默认三个成员：**gameplay、review、codeformat**；当前主会话是 lead。**editor** 仅在资产配置、内容自动化或编辑器测试取证需要时加入，不常驻。

| 成员 | 职责 | 工程权限 |
|---|---|---|
| gameplay | 设计职责、AS/C++玩法实现、验证及审查后修订 | 已授权范围内的文件/Bash/指定Monolith工具 |
| review | Perforce准确CL快照的正确性、网络、GAS/Mover、生命周期与资产回归 | 只读文件/文档查询；不能Bash/MCP/改CL |
| codeformat | Epic/项目规范、架构、类职责过载、依赖、重复和Clean Code | 同上，提建议不改文件 |
| editor（按需） | 资产/场景配置、测试取证、候选工具评估 | 已授权范围内的现有UE MCP，独占编辑器写入 |

## 开始使用

从项目根 `E:/UnrealEngine/Projecties/YanGame` **开启新Claude会话**，使新增agent/skill被发现。全部角色 `model: inherit`，不改变你选用的模型或权限模式。

### 原生 Agent Teams：交互式 CLI

官方Teams仍是实验功能；Windows用in-process，不要求tmux。以下在**项目根目录的Git Bash终端**执行，一次性设置开关，不写全局/项目settings：

```bash
CLAUDE_CODE_EXPERIMENTAL_AGENT_TEAMS=1 claude --teammate-mode in-process
```

进入交互会话后输入：

```text
/yan-ue-team 实现<具体需求>，允许修改<范围>，先给职责设计，批准后实施。
```

或：

```text
/yan-ue-team 只读审查 Perforce CL <编号> 的 <pending/shelf/submitted> 版本；检查正确性、代码规范和架构，不实施修改。
```

也可明确自然语言：创建原生Agent Team，使用agent type `gameplay`、`review`、`codeformat`，同名成员，当前会话lead；先读取本目录protocol。真正成功创建并确认身份后才报告 `TEAM_MODE: native`。

`-p`/Agent SDK不能用来生成原生teammate；不要用非交互命令假装完成Teams冒烟。不要手工写 `~/.claude/teams/.../config.json` 或项目teams.json，运行态由Claude生成。

### Desktop Code：子 Agent 模式

从项目根打开新会话，同样使用 `/yan-ue-team <任务>`。入口明确报告 `TEAM_MODE: subagents`，使用相同角色的自定义子Agent；lead派发、收集报告并组织修订。**它不是原生Team**，没有同等teammate生命周期/共享任务/点对点通信语义。

若当前工具列表未发现新角色/skill，先重开会话；不要以general-purpose加一段角色提示冒充已加载的工具限制。用户要求必须原生Team时不静默降级，应使用上述交互CLI。

新开会话的最小只读验收任务：

```text
/yan-ue-team 仅检查 Agents/Claude/protocol.md 的角色边界。gameplay列职责；review检查流程正确性；codeformat检查职责是否过载。禁止修改工程、运行Bash、调用编辑器或整理CL。
```

这是文档协作冒烟，不是UE玩法/CL取证验证。原生模式还应核对确实存在三个teammate；Desktop只验子Agent分工。

## 配置与共享资料

- [四个角色定义](../../.claude/agents/)：正式frontmatter和职责，不是Codex agent.toml。
- [团队入口](../../.claude/skills/yan-ue-team/SKILL.md)：手动触发、主会话运行，无context:fork。
- [领域资料路由](../../.claude/skills/yan-ue-context/SKILL.md)：复用根`.codex/skills`技术资料和Monolith权威文档，不复制四十份、不运行旧调度器。
- [共同协议](protocol.md)：设计审批、授权、所有权、CL快照、报告状态与验证。
- [Gameplay约定](references/gameplay.md)、[Review检查](references/review.md)、[规范/架构检查](references/codeformat.md)。
- **[全部16个仓库选型报告](references/tool-selection.md)**：逐项事实、优劣、来源、角色归属和未验证项。

teammate不应用definition.skills，in-process也不应用definition.mcpServers；所以通过角色正文/派发prompt显式Read资料，复用项目现有连接，不宣称每角色独立MCP连接。tools是实际工具白名单；skill allowed-tools不是权限隔离。本方案没有添加免审批allow规则、bypass模式或自动化hooks。

## 与原 Codex 方案的区别

原 [Agents/README.md](../README.md) 和原启动器保留，继续服务Codex；不要混用消息协议。Claude模式不执行旧SQLite队列、模型配置或角色agent.toml。

- P4精确版本语义保留；原review的定向reconcile/误入add清理迁到lead并要求相应授权，review工具边界真正只读。
- Codeformat新增架构/职责/Clean Code；行数不是God Object判断阈值，反射名迁移不是格式补丁。
- AS优先、蓝图配置资产、无硬编码ObjectPath等玩法约束保留；旧Development/LiveCoding说明不沿用，统一DebugGame与禁止LiveCoding。
- 独立审查、最多两轮修订和快照漂移复核是协作协议，**没有旧Python启动器的程序强制门禁/连接契约指纹**。
- 原生Teams不保证恢复in-process teammate；每会话一个team、lead固定、不嵌套。重新开始时明确重发任务和准确快照，不能假定旧成员还在。

## 工具选择与实际验证状态

Monolith继续主用，根HTTP端点须真实发现工具后核实身份/健康。同一资产只走一条写入链路。db-lyon是editor后续隔离评估首选、EngineWire为备选；mcp-unreal/harness仅作自动化参考，**当前均未接入**。

已核对本机独立CLI为2.1.287；该版本`claude agents`是后台会话管理，不是自定义角色清单。配置文件存在/静态检查通过不等于原生Team跑过。验收的实际执行情况见同目录`validation.md`（验证结束后生成），不能将待执行冒烟写成已通过。

本次不安装插件、不改现有.mcp.json、不恢复用户已删的hooks/settings、不运行UE构建/PIE、不整理真实CL、不提交Git/P4。

官方依据：[Teams](https://code.claude.com/docs/en/agent-teams) · [Subagents](https://code.claude.com/docs/en/sub-agents) · [Skills](https://code.claude.com/docs/en/skills) · [Desktop限制](https://code.claude.com/docs/en/desktop#whats-not-available-in-desktop)。
