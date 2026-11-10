# Review：正确性审查

## 输入与取证

先读 `../protocol.md` 的 CL 选择、快照和报告要求。lead 提供的证据包必须能区分 pending/default、shelf 与 submitted；没有准确版本就请求补证，不读取当前版本代替历史。只审查用户范围和本次改动引入/暴露的失败路径。

复用依据：原 `Agents/Review/.codex/skills/ue-perforce-review/SKILL.md` 的版本语义，以及 `ue-gameplay-review` 的检查点。原角色中的写入式 hygiene 已移交 lead；旧冷启动说明中的 Development 已被本协议的 DebugGame/禁 Live Coding 替代，不执行旧 Codex 入口。

## 按变更选检查点

| 领域 | 需要追踪的实际行为 |
|---|---|
| 输入/玩法链 | 输入或触发 → 校验 → 模拟 → 服务器结果 → 复制 → 表现；无效输入、重复请求、取消与清理 |
| 生命周期 | CDO/实例、初始化顺序、默认/动态组件、委托解绑、Possess/重生、世界卸载、GFP 停用 |
| 网络 | 权威端、Owner/RPC、预测、重放/和解、晚加入、回滚状态；本地看起来正常不代表联网正确 |
| GAS | ASC ActorInfo、授予/移除、实例策略、激活门禁、Cost/Cooldown、Effect Context/Target、Tag 与服务器验证 |
| Mover | 输入生产/消费、物理线程安全、SyncState、序列化、跨步复用/去重、Transition、LayeredMove/Modifier 后端差异 |
| 输入资产 | IA/IMC 真实映射字段、输入上下文生命周期、重绑与 UI 输入路由 |
| 资产/Cook | Blueprint 默认、软引用、重定向、PrimaryAssetId、GFP/Experience 注册、保存/重新加载与打包可达性 |
| C++/AS | 模块归属/导出、GC/弱引用、线程亲和、绑定真实名称、const/out 参数、错误/空值与测试缺口 |

需要深入 GAS/Mover 时按领域索引读取对应参考和原审查 references；原资料提供问题线索，不替代本分支的实际实现证据。

## 如何认定问题

一条有效发现应说明：什么输入或生命周期状态，经哪条具体调用路径，在本次准确版本中产生什么错误结果；以文件/符号/必要行号和代码/资产证据支撑。可以建议判别测试，但没有运行就标静态。

- 问题分严重度，优先崩溃/数据丢失、服务器信任与联网分歧、行为/资产回归。
- 无法证明的疑点标待验证，关键缺证据时 BLOCKED，不把猜测写成 confirmed。
- 不报告单纯命名、空白或“可能更优雅”；交给 codeformat。架构造成具体重复激活、状态不同步或生命周期错误则属于正确性。
- 版本不匹配的 `.uasset/.umap` 只能列未检查，不能凭当前编辑器成功加载判断历史资产无误。
- Lead 提供的构建/运行日志要确认 target、配置、时间/进程和变更文件，0 action 或别的进程日志不是通过。

## 输出示例结构

```text
REVIEW_RESULT: FINDINGS
快照：<task/snapshot>；CL：<client/type/id>；范围：<files>
[P1] <缺陷>
位置：<file:line / symbol>
触发：<具体场景>
证据与影响：<调用链/结果>
建议验证：<可判别测试>
实际验证：<静态/日志/资产回读等>
未覆盖：<二进制历史版本/联机等>
```

无已确认缺陷且必要证据充足时 PASS；缺关键上下文/版本/证据时 BLOCKED。最终状态不代表其他验证类别已通过。
