# Codex 的 Epic Unreal MCP 连接配置

仅在用户要求配置 Epic ToolsetRegistry MCP 时使用。安装 Skill 不会安装 UE 端插件或建立连接；当前项目若使用 Monolith/Rider，保留其原有协议与配置。本文件中的引擎命令来自上游，使用前核对当前引擎的实现。

## 检查前提

确认目标 `.uproject` 和引擎路径，检查引擎是否包含 `ModelContextProtocol`、`AllToolsets`。前者提供服务，后者汇总工具；也可按需要只启用具体 toolset 插件。按项目授权规则修改 `.uproject`，不要因加载此 Skill 自动修改配置或启动编辑器。

## 启动服务

在用户授权且编辑器运行时，通过 UE 控制台执行 `ModelContextProtocol.StartServer`。上游默认地址为 `http://127.0.0.1:8000/mcp`，实际端口和路径以当前配置为准。

可选自动启动配置位于项目的 `Saved/Config/<Platform>Editor/EditorPerProjectUserSettings.ini`：

```ini
[/Script/ModelContextProtocolEngine.ModelContextProtocolSettings]
bAutoStartServer=True
ServerPortNumber=8000
ServerUrlPath=/mcp
```

需要用户请求持久化配置时才修改。多个编辑器使用不同固定端口。

## Codex 客户端

Codex 使用 TOML 配置；Claude Code 的 `.mcp.json` 不能直接当作 Codex 项目配置。

若当前引擎支持，在控制台执行 `ModelContextProtocol.GenerateClientConfig Codex`。先查看生成位置与现有文件：上游说明 source build 可能写到包含 Engine 的工作区根目录，installed build 写到项目旁，且已有 `.codex/config.toml` 时生成器会拒绝覆盖。

也可在当前 Codex 工作区的 `.codex/config.toml` 合并以下条目，保留现有内容；项目配置受 Codex 的项目信任规则约束：

```toml
[mcp_servers.unreal-mcp]
url = "http://127.0.0.1:8000/mcp"
```

这只是配置示例，本包没有自动写入该条目。实际 URL 必须取自目标编辑器，不用默认端口猜测当前项目服务。

## 可选代理

先检查引擎的 `Engine/Plugins/Experimental/ModelContextProtocol/Extras/Proxy/README.md`。代理可在编辑器重启时保留客户端会话，但编辑器关闭时不能执行实时操作。

按当前引擎代理的实际命令行参数配置 Codex 的 STDIO MCP 条目。上游 `--mcp-json ... install` 命令修改 JSON 客户端配置，不能假定它会更新 Codex TOML；不要在没有核对代理文档时生成启动参数。使用一个连接入口，避免代理和直连重复连接同一服务。

## 验证

重新加载 Codex MCP 配置或开启新会话，确认实际工具中存在 `list_toolsets`、`describe_toolset` 和 `call_tool`，再做一次只读 UE 调用。多编辑器场景核对返回的项目或进程身份。代理显示 connected、清单可见和配置解析成功都不能替代这次实时验证。

故障处理见 [operations.md](operations.md)。Codex 配置依据：[MCP](https://developers.openai.com/codex/mcp)。
