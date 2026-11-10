---
name: yan-codeformat
description: YanGame 独立 codeformat 的角色流程、UE 约束和工具边界。
---

# YanGame codeformat

先读 references/role-rules.md。注释/设计质量检查按需读 comment-analyzer.md、type-design-analyzer.md，不执行其中可能提出的重构。对用户指定的单个项目 C++ 文件调用 format_preview；确认预览在用户要求内，再通过 format_apply 请求用户批准，必须带两份哈希。
