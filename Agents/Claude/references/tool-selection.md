# UE Skills / MCP 选型报告

核对日期：**2026-11-10**。目标：YanGame，UE5.8、C++/AngelScript、GAS、Mover、Perforce，已有 Monolith 和三个 unreal HTTP 端点。

## 结论与证据等级

**不叠加第二套常驻编辑器写入 MCP。** 当前采用四个角色定义，默认只启动 gameplay、review、codeformat；editor 按需加入并独占编辑器。现有工具优先，候选工具有明确归处，但本次**不安装、不新增连接、不改安全设置**。

- **已核实公开资料**：GitHub README、目录/API、选定源码/许可证。源码存在只说明实现可见，不证明运行正确。
- **上游声明**：UE 兼容范围、工具数量、测试成绩等，未在 YanGame 实机复验。不以 star/action 数量排名。
- **待核实**：访问失败、缺失许可证、未审计执行边界等。404 不证明仓库不存在；近名仓库不能冒充原地址。
- **本地证据**：根 `.mcp.json` 的配置与 `Plugins/Monolith/README.md` / `.uplugin`；未在此次选型中启动编辑器或逐项调用工具。插件 VersionName 为 0.23.0；README 的 action 数量是近似值，实时发现才准确。

| 用途 | 主用/采用 | 备选或参考 | 不做什么 |
|---|---|---|---|
| gameplay | 文件工具、现有 Monolith、领域资料；借鉴 Epic 工具发现/工具扩展方法 | 经确认可用的 Rider、AS API 由 lead 协调 | 不因 GAS 工具多就交出网络/预测设计判断 |
| review | 精确 P4 快照、完整调用链、lead 的资产/运行证据 | Monolith source/network/pipeline 结果由 lead 采集 | 不直接获得可写 MCP/Python/console |
| codeformat | 项目约定、Epic 标准、职责/依赖证据 | formatter 预览由 lead 提供 | 不接入场景工具；不把 Clean Code 变成机械拆类 |
| editor（按需） | 现有 Monolith；已核实的 unreal-yangame 作为单链路备选 | db-lyon 首选评估、EngineWire 次选；mcp-unreal/harness 作测试编排参考 | 不同时启用多套写桥；不默认部署云/AWS |

## 1. Epic 官方 UE Skills 插件

仓库：[epicgames/unreal-engine-skills-for-claude-code-plugin](https://github.com/epicgames/unreal-engine-skills-for-claude-code-plugin)。GitHub API 与实际 manifest 核对 MIT、v3.1.2；skills 目录确有三个技能，README 摘要并未列尽全部能力。

- **unreal-mcp**：依赖引擎 ModelContextProtocol/AllToolsets 和运行中的 MCP 服务，按 `list_toolsets → describe_toolset → call_tool` 动态发现，不应加载数百工具说明充满上下文。可选代理连接成功不证明编辑器就绪。
- **create-toolset**：优先检查 Python API 是否够用，必要时 C++，支持注册/注销、参数结构、异常/异步和工具测试；不是现成玩法业务实现。文档中的 C++ Live Coding 路径**不适用本项目**。
- **unreal-skill**：创建/修改/审阅**引擎内** Python 类或 UAsset Agent Skill，关注触发描述和指令质量。明确不用于 `.claude/skills/`；不能夸大为通用自动模型评估系统。
- **收益**：官方 ToolsetRegistry 路由和工具设计方法适合 gameplay/editor；review 可借鉴证据化验证，而非获写权限。
- **代价/限制**：依赖引擎端工具集，和 Monolith namespace/action 协议不是同一套；本地副本已经 Codex 改版。其 compat hooks 的归档位置与旧引用不匹配，不能直接恢复 hook 视为完成迁移。
- **选择**：采用设计方法和按需资料路由，**不安装、不启用本地改版插件**。

来源：[manifest](https://github.com/epicgames/unreal-engine-skills-for-claude-code-plugin/blob/main/.claude-plugin/plugin.json)、[create-toolset](https://github.com/epicgames/unreal-engine-skills-for-claude-code-plugin/blob/main/skills/create-toolset/SKILL.md)、[unreal-skill](https://github.com/epicgames/unreal-engine-skills-for-claude-code-plugin/blob/main/skills/unreal-skill/SKILL.md)、[unreal-mcp](https://github.com/epicgames/unreal-engine-skills-for-claude-code-plugin/blob/main/skills/unreal-mcp/SKILL.md)。

## 2. epicgames/unreal-mcp

[指定仓库](https://github.com/epicgames/unreal-mcp) 的页面/API 返回 404，无法公开核实 README、许可、兼容、工具或安全实现。不能因为 owner 名称就认定这个 URL 可访问、可安装，也不能用引擎自带 ModelContextProtocol 的存在证明该仓库能力。

**选择：暂不采用，等待准确地址或有权访问的资料。** 现有 HTTP 端点仍可独立按真实工具发现核实，不受这个 URL 不可见的结论影响。

## 3. UnrealClaude/UnrealClaude

[指定仓库](https://github.com/UnrealClaude/UnrealClaude) 页面/API 返回 404，公开组织查询当时没有可见仓库；未建立更名/迁移证据。

近名 [Natfii/UnrealClaude](https://github.com/Natfii/UnrealClaude) 是另一项可核实资料：README 面向 UE5.7，需 CLI 登录、插件编译/子模块和 Node 桥，声明编辑器聊天、Blueprint 与动画工具并提示可靠性边界。README 中出现绕过 CLI 权限的调用示例；隐藏脚本工具不等于禁止直接调用。许可 MIT 为 README 声明，本次未独立审计完整许可与全部安全实现。

**选择：指定地址暂不采用；近名项目也不替换本项目现有 Claude＋Monolith 链路。** 编辑器内聊天便利不足以抵消新后端、UE5.8 未验和执行权限维护成本。

## 4. EngineWire / ChiR24/Unreal_mcp

[仓库](https://github.com/ChiR24/Unreal_mcp) 公开，默认分支 dev，MIT；README 声称 UE5.0–5.8，支持原生 HTTP MCP 或 Node 20.19+ stdio 桥。需插件编译或适配发布包。

- **能力证据**：有 Blueprint 节点/Pin/变量/组件及批处理源码，覆盖内容/场景工具，不只是生成 Python 文本。
- **恢复边界**：Scoped Editor Transaction 只记录传入对象；保存包后不能靠 undo 撤销磁盘。Blueprint batch 普通失败尝试快照恢复，但最终编译失败路径仍尝试保存，不能称整个 batch 原子回滚。
- **安全/成本**：文档描述插件最终鉴权、scopes、操作绑定 consent，Python/console 要 admin；这些声明不等于已通过运行插件端到端安全验证。远程访问需单独安全设计，不能暴露端口即用。
- **适配**：editor 的 Blueprint/场景自动化备选；未核实 AS/Mover 专用正确性支持，review/codeformat 不需要再获可写桥。
- **选择**：第二顺位隔离评估，本次不安装；和 db-lyon 最多择一试点，不并行叠加。

来源：[安全与收据](https://github.com/ChiR24/Unreal_mcp/blob/dev/docs/security-and-receipts.md)、[事务实现](https://github.com/ChiR24/Unreal_mcp/blob/dev/plugins/EngineWire/Source/EngineWire/Private/Foundation/McpScopedEditorTransaction.cpp)、[Blueprint batch](https://github.com/ChiR24/Unreal_mcp/blob/dev/plugins/EngineWire/Source/EngineWire/Private/Domains/BlueprintGraph/McpBPGraphBatch.cpp)。

## 5. Flopperam/UnrealEngineMCP / Aura

[指定地址](https://github.com/Flopperam/UnrealEngineMCP) 页面/API 返回 404。实际可见近名仓库为 [flopperam/unreal-engine-mcp](https://github.com/flopperam/unreal-engine-mcp)，未证明它由指定地址更名。

- README 明确托管服务与本地开源是**不同代码库**，不能把托管城市/MetaSound/视觉等宣传算到本地版。
- 本地 README 列举 UE5.5+ 至5.7、Python3.12+与 C++ 插件；5.8 未证实。Python JSON TCP 客户端连接 localhost:55557，所读客户端无 token/TLS；不据此证明服务端只绑定本机。
- 发生未知结果后写重试有重复操作风险；未核实通用恢复。MIT 为 README 声明，许可文件完整性待核。
- **选择**：不采用。可以为 editor 场景流程提供思路，但本地重叠、托管数据边界和版本/许可成本高。

来源：[本地安装](https://github.com/flopperam/unreal-engine-mcp/blob/main/LOCAL_SETUP.md)、[客户端源码](https://github.com/flopperam/unreal-engine-mcp/blob/main/Python/unreal_mcp_server_advanced.py)。

## 6. db-lyon/ue-mcp / UE-MCP Studio

[仓库](https://github.com/db-lyon/ue-mcp) 公开、MIT；核对时 release v1.4.12（2026-11-06）。README 声称 Windows UE5.4–5.8、macOS/Linux5.6+，Node20+与 C++ 工具链。

- **能力证据**：真实 Blueprint graph 节点/连接/default 操作和编辑器桥；某些删除后的文本重建可能改变节点 ID 或丢失连接，调用成功仍需编译验证。
- **安全实现**：已读 BridgeServer 绑定 IPv4 localhost，OS 随机 session token，生成/发布失败拒绝连接。这比仅写“本地服务”有更多证据，但存在 Python handler；未证明每项动作具有只读细粒度分权。
- **Checkpoint**：独立 Git 存储在 Saved/UE_MCP_Bridge，不依赖项目 `.git`，文档支持 P4 项目。默认关闭，主要覆盖被拦截的保存/支持写入；不覆盖全部外部改动、未保存内存、P4 CL/历史。源码字节恢复后仍需编译与编辑器状态核验。
- `rollback.ts` 的逆调用计划不是整个系统原子事务证明；checkpoint 不能代替签出、专用 CL 和基线。
- **选择**：editor 后续隔离评估首选，尤其有跨文件恢复需求时；本次不安装，不向 reviewer 发桥接权限。

来源：[BridgeServer](https://github.com/db-lyon/ue-mcp/blob/main/plugin/ue_mcp_bridge/Source/UE_MCP_Bridge/Private/BridgeServer.cpp)、[Blueprint graph](https://github.com/db-lyon/ue-mcp/blob/main/plugin/ue_mcp_bridge/Source/UE_MCP_Bridge/Private/Handlers/Blueprint/BlueprintHandlers_Graph.cpp)、[checkpoint 文档](https://github.com/db-lyon/ue-mcp/blob/main/docs/checkpoints.md)、[rollback](https://github.com/db-lyon/ue-mcp/blob/main/src/flow/rollback.ts)。

## 7. cutehusky/ue5-mcp

[仓库](https://github.com/cutehusky/ue5-mcp) 公开、MIT；README 要求 UE5.7，测试声明为 Windows5.7.1，未核实5.8。需要插件编译、Python3.10–3.13。

- 目录/源码有函数图、变量、组件层级及其他领域工具，测试文件存在不代表全部通过。
- Python入口默认可自动安装依赖、动态导入工具；已读入口未见鉴权，所读 HTTP 实现不足以证明整个监听/授权策略。
- Blueprint helper 的局部代码未见事务不能证明全项目没有事务；README 明确部分 asset batch 可保留之前成功的写入。
- **选择**：editor 观察项，不部署。对 UE5.8＋现有 Monolith 的收益不足以覆盖新 Python/REST/插件维护面。

来源：[Python入口](https://github.com/cutehusky/ue5-mcp/blob/main/Python/MCP/mcp_server.py)、[BPUtils](https://github.com/cutehusky/ue5-mcp/blob/main/Source/UE5_MCP/Core/BPUtils.cpp)、[HTTP](https://github.com/cutehusky/ue5-mcp/blob/main/Source/UE5_MCP/API/Interface/HttpApp.cpp)。

## 8. mMo66666/Unreal-MCP-Skills

[仓库](https://github.com/mMo66666/Unreal-MCP-Skills) 是连接排障、影视和关卡设计的三个 Codex Skill，不是 MCP server。已读目录/API未明确许可证，公开可读不等于可复制再分发。

- navigator 实际依赖 Epic 风格 list_toolsets/describe_toolset/call_tool，不是 Monolith 封装。
- 先读后写、未知结果先查状态、隔离测试图、分阶段验证有参考价值，但只是工作流，不提供权限/回滚/沙箱。
- **选择**：editor 的思路参考；本次不复制、不启用，日后获许可也需改工具路由和 P4/项目约束。

来源：[navigator](https://github.com/mMo66666/Unreal-MCP-Skills/blob/main/skills/unreal-mcp-navigator-cn/SKILL.md)、[level design](https://github.com/mMo66666/Unreal-MCP-Skills/blob/main/skills/unreal-mcp-level-design-cn/SKILL.md)。

## 9. AlexKissiJr/UnrealMCP

[仓库](https://github.com/AlexKissiJr/UnrealMCP) 为 kvick-games/UnrealMCP 的 fork，README 明示 VERY WIP，版本说明同时出现5.3/5.5/预期5.0+，不能推导5.8；MIT 为 README 声明，完整许可未独立核。

C++ TCP JSON分发包含对象、Blueprint、材质及 Python能力。已读 TCP源码绑定 `FIPv4Address::Any` 并接受所有连接，该文件未见认证/TLS。流程依赖运行编辑器，无已建立 Headless证据。

**选择**：不接入，最多作 gameplay/editor 实现参考；当前能力重叠且默认网络暴露不适合保守生产配置。

来源：[TCP源码](https://github.com/AlexKissiJr/UnrealMCP/blob/master/Source/UnrealMCP/Private/MCPTCPServer.cpp)。

## 10. runreal/unreal-mcp

[仓库](https://github.com/runreal/unreal-mcp) README 声明 MIT、验证5.4起，未有本次核实的5.8专项验证。无需自研 C++ 插件，但仍需 Epic Python 编辑器插件和 Remote Execution，不是完全无插件/无编辑器。

`editor_run_python` 把字符串交给远程 runCommand，无已读到的命令白名单/沙箱；源码配置含组播239.0.0.1:6766和0.0.0.0绑定，localhost示例不能证明回环隔离。npx启动还需固定包版本并审查供应链。

**选择**：不接入。轻量 Python入口对已拥有 Monolith 的项目增益小，不能给 review/codeformat。

来源：[实际工具源码](https://github.com/runreal/unreal-mcp/blob/main/server/index.ts)。

## 11. edi3on/py-ue5-mcp-server

[仓库](https://github.com/edi3on/py-ue5-mcp-server) README 声明 MIT、UE5.x、Python3.10+和 Windows，文档有占位地址/启动文件不一致。已读工具通过 HTTP PUT 到127.0.0.1:30010的 remote/object/call。

真实可见能力主要是列 Actor、生成/变换/标签及示例；**没有在所读工具文件发现任意 Python eval/shell**，不能把它误归为同类代码执行桥。仍有编辑器写入和部分失败汇总风险，未建立完整回滚或 Headless。

**选择**：仅 Remote Control原型参考，不适合作为复杂玩法核心平台。

来源：[Python工具](https://github.com/edi3on/py-ue5-mcp-server/blob/main/ue5-mcp_server.py)。

## 12. Natfii/ue5-mcp-bridge

[仓库](https://github.com/Natfii/ue5-mcp-bridge) 是 Node MCP桥，README 仍有旧名引用，不能仅据此确认改名链；文档面向5.7，5.8待验。

- 调用后端 `/mcp/status`、`/mcp/tools`、`/mcp/tool/<name>`，含异步及同步回退，通常依赖 UnrealClaude HTTP后端；不是独立 Unreal能力实现。
- 默认localhost但地址可配；已读辅助文件未建立认证/HTTPS/主机限制。模拟 HTTP测试不等于 UE Headless测试。
- **LICENSE 有附加可见署名及在其他 MCP/AI工具使用时披露条款，不能简写为无附加条件的 MIT。**
- **选择**：不采用，连接器思路参考；多一层后端和许可成本，收益低。

来源：[LICENSE](https://github.com/Natfii/ue5-mcp-bridge/blob/master/LICENSE)、[lib.js](https://github.com/Natfii/ue5-mcp-bridge/blob/master/lib.js)。

## 13. remiphilippe/mcp-unreal

[仓库](https://github.com/remiphilippe/mcp-unreal) Go MCP服务，声明 Apache-2.0、目标5.7，未验证5.8。设计文档含路线图/占位内容，不能当全部实现证据。

- headless/test.go确实启动配置的 UE进程，调用 Automation RunTests；非视觉测试添加-nullrhi/-unattended，视觉测试仍需渲染。
- 因而是**无渲染/独立 UE进程测试**实现，不是无需UE；完整 Cook/Pak/构建声明不能仅凭该文件认定全部可靠。
- filter拼到-ExecCmds中，存在 Unreal控制台命令边界；不能未经证据升级成shell注入断言。成功判定依赖日志解析，需交叉验证退出码与测试报告。
- **选择**：editor/automation 的差异化源码参考；后续只评估外部构建/测试部分，不引入LiveCoding/第二套编辑器写桥。

来源：[测试实现](https://github.com/remiphilippe/mcp-unreal/blob/main/internal/headless/test.go)、[架构/路线图](https://github.com/remiphilippe/mcp-unreal/blob/main/IMPLEMENTATION.md)。

## 14. oliver-io/unreal-harness

[仓库](https://github.com/oliver-io/unreal-harness) 含插件、Bun服务、测试与agent流程，README声明MIT、UE5.7；不是只有工具列表，5.8待验。

服务文档明确代码执行 **not a security sandbox**；worker隔离是崩溃/时间控制，不是权限隔离。本地端口与单用户定位不能当共享远程服务的安全方案。纯逻辑单元测试不需编辑器，不证明完整UE Headless。AWS/Pulumi/外部模型集成是额外选择，不默认接入。

**选择**：editor 的测试编排参考，不整体引入，不靠它替代 gameplay 的 GAS/Mover语义验证或 codeformat质量判断。

来源：[服务说明](https://github.com/oliver-io/unreal-harness/blob/main/src/server/README.md)、[服务源码目录](https://github.com/oliver-io/unreal-harness/tree/main/src/server/src)。

## 15. believer-oss/Claireon

[仓库](https://github.com/believer-oss/Claireon) 公开，Beta；README声明MIT及第三方许可、测试5.5起、主要Windows64，未专项验证5.8。

- HTTP MCP、tool_search动态发现、python_execute提供高权限编辑器操作。
- **SECURITY.md明确 Python无沙箱、可访问文件/网络/UE，编辑器监听所有接口，默认直接访问无需凭据，Origin/Host检查可绕过并依赖防火墙。** 不能宣传为已具完整团队局域网隔离。
- 可选代理回环绑定并向编辑器带会话bearer，本地客户端到代理仍不认证。编辑器关闭时能读磁盘 prompts不代表离线编辑器操作。
- **选择**：只参考发现/代理设计，不增加到三主角色。真要评估需独立环境、安全审查和5.8验证。

来源：[正式安全策略](https://github.com/believer-oss/Claireon/blob/main/SECURITY.md)。

## 16. Epic Remote Control Runtime Extension

[epicgames/unreal-engine-python-remote-control](https://github.com/epicgames/unreal-engine-python-remote-control) 指定URL返回404，本次无法公开核实许可、维护、运行时/PIE接口与安全能力。可能是地址、可见性或授权问题，不能确定原因。

**选择：暂不采用，等待准确可访问来源。** 引擎 Remote Control、Python Remote Execution的通用文档不是这个仓库的实现证据，更不能据此保证在 PIE里任意调用GameMode/Pawn或跨端RPC安全。

## 现有 Monolith 的取舍与红线

本地已有约26个namespace的源码/资产/编辑器能力；按本地文档支持5.7/5.8，namespace dispatch和离线索引减少工具上下文。优先复用能减少插件编译、端口、Python/Node依赖和数据一致性维护面。

但“已使用”不代表没有风险：本地 README明确 HTTP9316可能监听所有接口、CORS不等于认证，应按实际部署核查防火墙/服务策略；本次未修改任何网络设置。通用Python/console/dispatcher是高权限入口，文件只读不约束编辑器资产写入。现有项目还有写调用不标脏、只读包存盘失败、暂停线程请求阻塞等已知边界，按具体版本验证，不把上游成功响应当保证。

共同准入条件（未来另获部署授权后才执行）：

1. 明确一个现有工具无法覆盖的能力缺口；固定repo/ref/release与许可，不按工具数量决定。
2. 独立测试地图/编辑器或P4 workspace，专用CL；不与主编辑器同时写同一包，不自动submit。
3. 分别验证checkout、保存、编译、冷加载、失败/超时后的状态与恢复；undo ≠ 磁盘checkpoint ≠ P4 revert。
4. 检查实际绑定地址、认证、任意脚本/console和数据去向；本地桥不等于模型不接收项目数据。
5. UE5.8＋AS/GAS/Mover＋网络的专项行为单独测试。没有候选的公开资料可证明这整套栈自动正确。
6. Codeformat不需要编辑器权限；Review只消费准确证据，不能以便利为由扩大工具白名单。

## Claude 原生配置依据

- [Agent Teams](https://code.claude.com/docs/en/agent-teams)：交互式CLI、in-process、实验开关、teammate定义与运行时限制。
- [自定义Subagents](https://code.claude.com/docs/en/sub-agents)：tools/disallowedTools、model及能力边界。
- [Skills](https://code.claude.com/docs/en/skills)：手动入口、参数、skill加载；allowed-tools不是隔离白名单。
- [Desktop不支持的功能](https://code.claude.com/docs/en/desktop#whats-not-available-in-desktop)：原生Teams不可在Desktop直接运行。

以上是截至核对日的选型，不是对全部仓库的完整安全审计。没有下载执行候选源码、安装插件或进行UE实机验证。
