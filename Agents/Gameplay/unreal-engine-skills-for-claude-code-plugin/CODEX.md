# Codex 本地适配

基于 Epic Games 上游提交 `0e27bde`，上游版本 `3.1.2`。本地适配版本 `3.1.2-codex.1`，许可证仍为 MIT；这不是 Epic Games 官方发布的 Codex 版本。

## 包结构

- `plugin.json`：portable Agent Plugins 清单，包含 OpenAI 展示信息。
- `.codex-plugin/plugin.json`：Codex 兼容清单，指向 `skills/`。
- `skills/unreal-mcp`：通过实际连接发现 UE 编辑器工具并执行操作。
- `skills/create-toolset`：C++/Python ToolsetRegistry 工具开发。
- `skills/unreal-skill`：UE 内部 Agent Skill 的 Python/UAsset 开发。
- `compat/claude-code-hooks/`：保留上游 Claude Code Hook 作为参考，不在 Codex 中启用。
- `.claude-plugin/plugin.json`、`README.md`：保留上游清单和说明，Codex 用法以本文为准。

## 工作区自动发现

本机 Codex 的 `skills/list` 实测能够扫描 Gameplay 的 `.codex/skills/`。三个 Skill 已作为实际目录安装在该位置。初次尝试的 Windows Junction 未被本机扫描器识别，已归档，当前使用实际目录。各 Skill 的 `agents/openai.yaml` 允许按任务自动匹配。

从 `E:\UnrealEngine\Projecties\YanGame\Agents\Gameplay` 启动新的 Codex 会话后，可以发现 `unreal-mcp`、`create-toolset` 和 `unreal-skill`。已通过本机 `codex app-server` 的只读 `skills/list` 确认三者 `enabled: true`。匹配任务时加载相关指令，也可显式使用 `$unreal-mcp`、`$create-toolset`、`$unreal-skill`。

插件包的 `skills/` 为分发源，Gameplay 的 `.codex/skills/` 为本机安装副本。更新分发源后，需要同步对应安装目录并重新校验。新版官方文档推荐 `.agents/skills/`；切换扫描目录前应先在实际客户端验证，避免两个位置重复安装同名 Skill。`compat/discovery-junctions/` 保留了初次验证的本机链接，不是加载入口，也不应随插件分发。

这属于工作区 Skill 自动发现，不代表已在插件管理界面安装。Gameplay 下的 `.agents/plugins/marketplace.json` 提供本地插件目录；若希望安装整个插件，可在该目录执行：

```powershell
codex plugin marketplace add .
codex plugin add unreal-engine-skills@yangame-gameplay-local
```

以上安装命令会使用 Codex 用户配置和插件缓存，本次转换没有执行。安装插件后，同名工作区 Skill 与插件 Skill 可能同时出现；届时选择一种加载方式即可。

## 编辑器连接

包内没有预设或启用 MCP 地址。先按当前会话可用工具判断连接；现有 Monolith/Rider 仍遵循 Gameplay 的 AGENTS.md，不用 ToolsetRegistry 的协议替代它们。只有使用 Epic 的 `ModelContextProtocol` / `AllToolsets` 服务时，才按 `skills/unreal-mcp/references/setup.md` 配置 `unreal-mcp`。

Claude Code 的 SessionStart Hook 依赖 Bash 和 Claude 专用输出格式，未直接移植。现有 Gameplay AGENTS.md 提供 UE 项目规则；Skill 选择使用 Codex 原生发现机制。本次没有修改只读的 Gameplay AGENTS.md。

## 验证边界

本机已验证清单解析、目录路径、三个 Skill 的格式和实际发现状态。插件管理界面安装和真实编辑器调用尚未验证，不能用技能枚举成功代替。

参考：[插件格式](https://developers.openai.com/plugins/build/plugins)、[Skill 发现机制](https://learn.chatgpt.com/docs/build-skills)。
