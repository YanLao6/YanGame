# 本机 Agent 通信

> **Claude 版本**：见 [Claude UE 团队](Claude/README.md)，包含 gameplay、review、codeformat 和按需 editor，以及全部候选仓库选型。下面保留的是 Codex 启动器说明，两者不混用。

启动器从 `Agents/*/.codex/agent.toml` 自动发现角色。每个角色使用独立的 Codex App Server 进程、技能启用集合、MCP 连接和会话，通过 SQLite 队列中的显式消息协作。沿用当前 ChatGPT 登录；模型可用性和用量限制仍由账户决定。

## 运行

要求 Python 3.11+、已安装并登录的 `codex` CLI。在项目根目录执行：

```powershell
python .codex/scripts/agent_team.py inspect
python .codex/scripts/agent_team.py smoke --first Gameplay --second Review
python .codex/scripts/agent_team.py run --to Gameplay --message '只读分析指定接口，并请 Review 独立复核职责边界。'
```

`inspect` 不发起模型回合，检查实际技能集合、有效连接配置、连接健康状态和工具契约。`smoke` 实际运行三个模型回合，验证发送、随机挑战回复和收件确认，会使用账户额度。脚本不会静默切换到另一个模型。

命令输出运行标识；同一运行可继续投递：

```powershell
python .codex/scripts/agent_team.py messages --run <运行标识>
python .codex/scripts/agent_team.py send --run <运行标识> --to Review --message '继续检查之前的接口，只读。'
python .codex/scripts/agent_team.py drain --run <运行标识>
```

`send` 仅入队，`drain` 才唤醒接收方。每个角色的回合结束后再投递下一条消息，不轮询等待回复。最终回答会打印到命令输出；需要给队友的信息必须显式通过通信 MCP 发送。

## 新增或调整角色

角色名称取自文件夹，使用英文字母开头，后续允许字母、数字、下划线和连字符，最多 48 字符；`Coordinator` 保留。目录示例：

```text
Agents/
  Gameplay/.codex/agent.toml
           .codex/skills/<任意层级>/SKILL.md
  Review/.codex/agent.toml
         .codex/skills/ue-perforce-review/SKILL.md
         .codex/skills/ue-gameplay-review/SKILL.md
```

`agent.toml` 示例：

```toml
model = "gpt-6.1-sol"
model_reasoning_effort = "medium"
developer_instructions = "负责只读资料核查，向提出问题的队友报告证据和边界。"
```

通信 MCP 默认由启动器提供，无须为新角色复制实现。已有配置可保留显式 `team` 配置；占位符 `{python}`、`{script}`、`{database}`、`{run}`、`{agent}`、`{project}` 由启动器展开。

`agent.toml` 专门用于角色配置，不使用会被 Codex 自动加载合并的 `.codex/config.toml`。技能在 `.codex/skills/` 递归发现，也允许没有技能。每个角色内部启用的技能名称必须唯一；不同角色可以有同名技能。技能正文、references 和 scripts 等角色配置目录下的文件均参与配置变化检测。

## 独立 MCP 与工具契约

业务 MCP 分别配置在角色 `agent.toml` 的 `[mcp_servers.<名称>]` 下，支持本机 stdio 和 HTTP。Gameplay 中原有 Rider 地址默认禁用，启用前核对当前服务地址和认证。

启动器禁用继承的连接，并为本角色每个启用的连接生成独立运行名称，例如逻辑名称 `docs` 对应 `docs_<摘要>`。不同角色的同名连接不会合并。运行名称映射通过启动检查结果和角色指令提供；调用工具时使用实际名称。

新增外部连接后，先显式采集其工具契约：

```powershell
python .codex/scripts/agent_team.py capture-tools --agent Gameplay
```

该命令只连接服务并读取工具清单，不调用业务工具、不发起模型回合，写入该角色 `.codex/mcp-tools.json`。查看文件，确认工具名称、说明、inputSchema、outputSchema 和 annotations 符合预期，再执行 `inspect`。不要在未知工具变化后不经审阅直接重新采集。通信连接的契约从本地实现生成，随角色名单更新。

在任务投递前，脚本核对：

- 启用的技能路径是否与角色目录完全一致。
- MCP 实际生效的完整配置是否匹配，包括命令、参数、环境变量声明、URL、headers、工具审批和其他已声明字段；未声明的继承字段也会被拦截。
- 每个启用服务是否连接成功，工具清单是否与已确认契约完全一致。

任一检查不一致就停止，不交给模型猜测。仅通信 MCP 的三个工具显式允许无人值守调用；其他服务的认证和工具审批需另行配置，不能从通信授权推导业务操作授权。有效配置回读响应在事件日志中隐藏，差异错误只显示字段名，不输出凭据值。

## 配置指纹与上下文

指纹覆盖角色目录、角色名单、技能与配套文件内容、适用指令、环境摘要、实际有效配置、工具契约和运行时版本。恢复同一运行时：

- 指纹相同：恢复该角色原会话，保留本轮任务上下文。
- 指纹变化：创建新会话，不复制旧聊天、旧工具结果、旧技能正文或自动生成的交接摘要。
- 旧记录没有指纹：创建新会话；原历史仍保留在本机，但不会自动注入。
- 会话记录存在但运行时找不到历史：建立新会话，并报告 `recreated`。

每次投递前重新检查配置和工具。不要在回合执行中热改配置；脚本发现执行期间来源发生变化会停止并将该消息标为失败，不能撤回模型在变化前已经看见的内容。

配置筛选不是操作系统隔离。公共 AGENTS.md、运行时基础指令和本轮明确收到的消息仍属于必要上下文；两个角色共享文件系统和登录，也能通过普通文件读取访问有权限的路径。脚本不会自动把旧历史带入新会话，但没有承诺禁止 Agent 主动读取共享文件或显式请求旧消息。

## 状态、测试与边界

消息、会话指纹与历史、App Server 事件及错误日志在 `Saved/AgentTeam/`，该目录已被 Perforce ignore 排除。日志可能包含任务内容。会话历史不会因新建会话被物理删除。

默认仅用于只读任务，不提供自动修改工程、构建或运行 UE 的模式。MCP 工具写入不能由文件只读沙箱等价约束，业务工具仍需单独授权。默认最多六条消息、每回合 180 秒，可通过 `--max-turns`、`--timeout` 调整。失败消息不自动重试，未处理队列保留。异常退出留下的锁或 `processing` 状态，需先确认旧进程已退出再处理。

```powershell
python -m unittest discover -s .codex/scripts/tests -p 'test_agent_team*.py' -v

# 包含真实本机协议检查，不发起模型回合。
$env:AGENT_TEAM_LIVE_TESTS = '1'
python -m unittest discover -s .codex/scripts/tests -p 'test_agent_team*.py' -v
```

本机协议检查在 `Saved/AgentTeam` 内创建临时项目，覆盖动态角色、嵌套同名技能、技能变化后的新会话、原会话恢复、同名 MCP 的不同传输配置和工具契约漂移。实际模型通信另由 `smoke` 验证。`--project` 可指定其他具有相同 Agents 目录结构的项目。
