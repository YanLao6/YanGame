# Mover 审查依据

用于 CL 涉及 Mover 的输入生产、模拟、跨线程消费、网络回滚或 Ability 桥接。检查目标是游戏帧与模拟帧不一致时的行为、防作弊边界和职责耦合，不重复维护 Mover API 手册。

## 权威资料与接口

- 先读 [ue-mover](../../ue-mover/SKILL.md) 的 Tick Flow、Input/Sync State、Backends；实际使用 ChaosMover 时再读 [ChaosMover](../../ue-mover/references/chaosmover.md)。确认当前 backend、线程、步长与 sim-action 配置，不把固定步长假设套用所有 Mover backend。
- 项目边界以 [Mover input contract](../../yan-systems/references/mover-input-contract.md) 为准。字段以 `Plugins/YanGameCore/Source/YanGameMover/Public/YanMoverDataModelTypes.h` 中的 `FYanCharacterInputs` 为准；写入复用 `UMoverInputAbility::ProduceMoverInput`，模拟裁决复用现有 Mode / Transition，跨 Pawn 权威动作查找现有 AuthorityComponent。
- 依据具体符号查阅 `E:/UnrealEngine/Engine/Plugins/Experimental/Mover/Source`。例如 `FMoverTimeStep` 的 `StepMs` 是步长，`BaseSimTimeMs` 是起始模拟时间，`ServerFrame` 是模拟帧标识。不能仅依据参数名 `SimTimeMs` 判定时间语义，要追踪调用方实参。

## 游戏帧与模拟帧差异

先画出数据路径：输入事件 → 输入生产 → 网络输入历史 → 模拟步/子步 → finalize → game-thread 业务消费。逐个标注时钟、线程、数据保存位置、消费与清除时机。

| 检查点 | 查找的具体故障 |
|---|---|
| 一帧内 0、1 或多个模拟步 | game tick 设置并清除的脉冲是否未进入任何模拟命令；一个命令是否被多个子步/消费者重复执行 |
| 一个 game tick 间多个模拟输出 | GT 只读最后一个输出是否漏掉中间事件；同一个输出被多个 GT tick 读取是否重复施力、扣费或结算 |
| 持续意图与一次动作 | 跨 tick-domain 的意图是否按现有契约持续保存；一次动作是否有模拟侧状态/事件标识去重；释放、取消、失去控制后是否清除 |
| 时间与积分 | 模拟逻辑是否使用该步的 `StepMs`，而非 World DeltaSeconds、墙钟、帧数或 GT Timer；毫秒/秒、绝对时刻/时长是否混用；子步剩余时间是否被重复积分 |
| 状态恢复与 resim | 影响未来模拟的可变状态是否恢复并正确序列化/协调；重放是否旁路读取摄像机、Actor、GAS 当前状态或未恢复的对象成员 |
| 模拟结果到副作用 | 回滚/重复 finalize 是否重复触发伤害、GAS 结算或表现；不能用跳过所有 resim 来掩盖必须重建的模拟状态 |

单帧脉冲不是一概错误：同一模拟帧完成消费且输入历史可重放时可以成立。持续标志也不自动代表安全，必须检查确认、退出和去重；复用现有机制，避免另建事件队列或并行状态。

## 可作弊漏洞

把输入字段视为客户端可控请求，沿 `NetSerialize` → 服务器消费 → 权威结果定位信任边界：

- 模式、锚点、瞬移终点、目标位置、时间戳、速度、数组长度是否能由客户端任意构造；检查非有限数值、越界、过期数据与重复意图对移动/其他 Pawn 的影响。
- 服务器是否依据适用规则验证能力许可、距离、视向、碰撞可达性、目标有效性以及动作频率；定位真实消费处及其已有防护，不能只凭客户端检查或 `HasAuthority()` 判断安全。
- 直接伪造 Mover 输入是否绕过 Ability 激活、GAS cost/cooldown 或项目模拟侧限制。明确客户端控制的字段、缺失检查和可达结果后再报告。
- 客户端几何快照用于确定性重放，不等于经过服务器验证。项目契约已有“信任上传坐标”的边界和未实现的加固项；区分已知风险与本 CL 新增/扩大风险，不要求两端独立重算碰撞结果来破坏预测一致性。
- sim action 的调度、重复事件处理与权限按实际 backend 路径核实。不能仅因使用 server-authoritative API 就假设传入参数可信。

## 耦合度

- Ability 生产意图，Mode / Transition 依据复制输入与同步状态裁决移动；GT 的目标解析和权威动作通过既有模块接口衔接。检查是否旁路切模式、直接写 Transform、读取 GT 对象或跨 Pawn 写输入。
- 检查 GAS 与 Mover 是否各保存同一移动状态、疲劳/冷却规则或重复进入退出判定。复用已存在的模拟状态及纯判定接口，不把不同业务语义强行合并。
- 追踪 `UMoverInputAbility` 的注册、Avatar 切换和解绑，确认旧 Mover 不再持有输入源/委托。组件、Feature 与模块依赖是否遵守原生命周期和方向。

## 建议验证条件

按风险提出验证，不默认修改编辑器配置。例：固定模拟步长保持不变，游戏帧率分别低于、接近、高于模拟频率，再插入短暂卡顿；这是待执行的采样覆盖条件，不是通过阈值。

记录实际 backend、GT FPS、sim Hz/步长、客户端/服务器角色、延迟/丢包、操作序列和日志。比较同一动作的次数、时长、模式进入退出、权威结果与回滚表现；对脉冲漏采样和重复消费分别检查。未经运行，只报告静态路径证据及尚未覆盖的帧率条件。
