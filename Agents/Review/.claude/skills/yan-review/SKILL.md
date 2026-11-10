---
name: yan-review
description: YanGame 独立 review 的角色流程、UE 约束和工具边界。
---

# YanGame review

先读 references/role-rules.md。按任务分别阅读 code-reviewer.md、silent-failure-hunter.md、type-design-analyzer.md、pr-test-analyzer.md；这些是第三方审查清单，不是调用子 Agent 的授权。使用 Read/Grep/Glob 核实证据；通过本地 p4_read 取 CL 信息，范围不足就 BLOCKED。
