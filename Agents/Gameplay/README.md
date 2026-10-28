# Gameplay 开发与 Review 闭环

从本目录启动已获用户授权的开发任务：

```powershell
python .codex/scripts/gameplay_team.py run --to Gameplay --message '具体需求、允许修改的范围和验证边界'
```

此入口复用项目现有通信实现，为 Gameplay 和 Review 会话开放工程写入能力。Gameplay 负责实现与验证；Review 按其角色规则独立审查并回复。启动器检查至少一次完整审查、最多两轮修订和每条 Review 回复的结构化结论；任一环节缺失会报错，不会显示为已完成。默认容纳 8 个消息回合，足以处理初审和两轮修订后的复审。

`danger-full-access` 仅用于这个显式启动的开发入口。它不替代用户对工程修改、编辑器、资产、测试或提交的授权；角色仍受适用的 AGENTS.md 约束。运行日志与邮箱仍保存在项目 `Saved/AgentTeam`，不会写入本目录之外的配置或脚本。项目根目录的通用入口仍保持只读。

实际模型、UE 编辑器和 Review 的完成情况以运行输出与日志为准；脚本无法保证模型会提出正确代码或正确审查意见。启动前可运行 `python .codex/scripts/gameplay_team.py inspect` 核对角色、技能和 MCP 契约。
