# GAS 审查依据

用于 CL 涉及 Ability、ASC、GameplayEffect、Attribute、TargetData、能力授予或 gate。重点是客户端请求进入权威结算的边界，以及规则和生命周期的耦合。

## 权威资料与接口

- 先读 [ue-gameplay-abilities](../../ue-gameplay-abilities/SKILL.md) 对应职责章节与 [ModularGameplayAbilities](../../ue-gameplay-abilities/references/modular-gameplay-abilities.md)。AngelScript 绑定不确定时按 [ue-angelscript](../../ue-angelscript/SKILL.md) 查询实际绑定与项目类，不把通用示例当成项目接口。
- ASC 解析复用 `UVerbMessageHelpers::GetAbilitySystemComponentFromObject`；初始化与卸载使用 `UModularAbilityExtensionComponent` 的现有通知；授予与撤销沿 AbilitySet、PawnDataFragment 或 GameFeatureAction 的既有路径。
- 激活策略、ActivationGroup、AdditionalCosts、AbilityGate、TagRelationshipMapping 和已有 GE/Attribute 是优先检查的权威实现，不新增平行 manager 或另存一套条件。
- 框架行为查阅 `E:/UnrealEngine/Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities`。例如 `UAbilitySystemComponent::ServerSetReplicatedTargetData_Validate` 的结构检查并不证明射程、遮挡或命中合法；继续追踪项目 TargetData 消费者。

## 可作弊漏洞

沿输入/RPC/TargetData/GameplayEvent → Ability → commit → GE/Execution → Attribute 或目标动作建立证据链。

| 检查点 | 必须核实的边界 |
|---|---|
| 激活与结束 | 实际 NetExecutionPolicy/NetSecurityPolicy 是否允许客户端发起对应动作；服务器是否检查 spec 归属、能力授予、gate、阻止标签及适用的状态；客户端能否提前结束强制状态 |
| 成本与冷却 | 是否沿项目 `CheckCost` / `ApplyCost` / AdditionalCosts 以及 commit 路径执行；分离 cost/cooldown 或命中后付费的设计是否漏付、重复付费或在失败后仍结算 |
| TargetData 与目标 | 上传 Actor、HitResult、起点/终点、数量和时间是否在服务器消费前按该玩法检查；检查归属、距离、视向、遮挡、阵营、目标存活及数量边界，允许有依据的延迟容差 |
| 数值与事件 | 客户端可控 SetByCaller、GE class/level、事件 Tag、damage、heal 或资源量是否进入权威计算；检查负值、非有限值、极端值与未经授权的效果选择 |
| 重复/过期数据 | 同一激活、目标回调或重发请求是否能重复结算；TargetData 缓存、委托和 task 是否按既有 API 正确消费、清理；旧 Avatar/结束后的消息能否继续生效 |
| 授予与状态变更 | `GiveAbility`、启动 GE、Attribute 修改及战绩/资源是否走权威路径；UI、Cue、动画通知或客户端 loose tag 是否被当作服务器许可 |

LocalPredicted、PredictionKey、Reliable RPC 或服务端执行本身都不证明业务输入合法。预测副本与服务器各运行一次也不自动表示重复扣费；要核实框架 reconciliation、项目 prediction window 与最终权威结果。

没有直接调用 `CommitAbility` 不能单独定为缺陷：检查基类、task、分离 commit 和明确的免费技能设计。审查对象是实际付费/冷却行为，而非固定函数名。

项目已记录的客户端权威命中风险应引用原契约；报告本 CL 是否新增路径、扩大可控参数或削弱既有校验，避免将无关历史风险当作新漏洞。

## 耦合度

- 检查 Ability 是否绕过已有 ASC gate、AdditionalCosts、TagRelationshipMapping，复制装备许可、资源、互斥或冷却规则。推荐扩展原职责接口，避免 UI/Ability/组件各判定一遍。
- ASC 位于 PlayerState 且跨重生存在；Avatar、Pawn 组件及其绑定可能更换。检查初始化通知、EndAbility/取消/死亡/Feature 卸载的清理，授予句柄只撤销自己拥有的内容，不清空整个 ASC。
- 检查 Ability 对具体 Hero、Controller、UI、装备实现的硬依赖是否必要；数据装配、Spec SourceObject、现有组件接口与展示数据能否覆盖需求。指出真实依赖和受影响路径，不以 cast 数量衡量耦合度。
- Mover 交界同时读取 [Mover 审查](mover-review.md) 及项目 input contract：移动裁决不能旁路读取即时 GAS 状态破坏重放；伤害与命中结算沿 GAS 路径。不要把移动疲劳和 GAS 资源仅因外观相似合并，也不要在两层复制同一规则。
- 跨 GameFeature 的引用与 GameplayTag 命名遵循本地契约；通用模块不能反向依赖某个玩法类或资产。

## 建议验证条件

依据证据提出正常激活、拒绝激活、无资源、冷却中、取消、重生/Avatar 切换和 Feature 卸载的必要场景。涉及客户端参数时增加无效目标、越界数值、重复/过期请求的隔离验证，检查最终服务器结果和拒绝路径。

记录服务器/客户端角色、预测策略、输入、效果/属性前后值与日志。静态可确认的缺少校验与动态可利用性分开报告；未运行攻击输入时不宣称已复现漏洞，也不未经授权修改线上或当前对局状态。
