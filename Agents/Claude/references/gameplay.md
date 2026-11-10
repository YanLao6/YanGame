# Gameplay：迁移后的开发约定

本文件从原 `Agents/Gameplay/AGENTS.md` 提炼玩法约定，移除了 Codex 调度语法，并消除旧 Live Coding/Development 验证说明。它是 Claude gameplay 角色规则，不自动推广到全部目录。

## 职责先于实现

设计至少说明：需求/验收、每个类与结构体的单一业务职责、状态拥有者、依赖方向、初始化/销毁、服务器权威与客户端预测、AS/C++/资产划分，以及复用哪些项目系统。用户批准后写代码；避免为了“先抽象”先造一套不需要的基类/接口。

- 贴合 UE 框架，查真实 UClass/函数实现与项目调用方。
- AS 写业务逻辑；C++ 处理必要引擎扩展、性能敏感底层、反射/脚本绑定缺口。
- 蓝图/DataAsset/GE/IA/IMC 配置和引用资产，不使用蓝图节点承载玩法业务。不在 C++/AS 硬编码资产 ObjectPath；由可 Cook 的配置资产提供引用。
- 引擎参考为 `E:/UnrealEngine/Engine`；Lyra 参考为 `E:/UE/Lyra`，访问范围须获准。读取参考不等于把其类名、资产路径、CMC 假设或内部约定搬来。
- 有意义的名称，避免额外 Yan/Lyra 前后缀；仍保留 UE 类型规则与 Server/Client 等语义。迁移既有反射名必须单独评估引用/重定向，不能因命名偏好顺手改。

## 实现检查

- Actor/Component：CDO 与实例分开，默认子对象与运行时组件分开，登记/注销与真实生命周期一致，考虑换 Pawn、重生、EndPlay 和 GFP 停用。
- GAS：ASC 所属、ActorInfo、授予/移除、实例/CDO、取消、Cost/Cooldown、Tag 和网络预测均查完整链路。
- Mover：不假定 ACharacter/CMC；跨帧模拟状态、输入脉冲、回滚/序列化/去重、物理线程窗口按实际后端核实。
- 网络：服务端验证、Owner/NetAddressable、预测重放、晚加入和跨图生命周期。不以本机 Python call_method 的效果证明 RPC 路由。
- 资产：GameFeature 注册、Experience/PawnData、PrimaryAssetId、Cook 可达性、软引用与 Blueprint 默认配置分开核实。
- UI/输入：复用项目 InputTag/IA/IMC、UIExtension/CommonUI 和属性读取链路，避免另造全局管理器。

## 编码与导出

- 花括号不省略；注释说明意图/约束/边界，不记开发过程、踩坑、阶段号或 AI 工具名。公开 API 用简明文档注释，内部以名称与少量意图注释为主。
- Override 可按项目 `//~Begin ...Interface` / `//~End ...Interface` 分组。不无意义添加 Category，实际分类遵从目标模块约定。
- UE C++ UCLASS 使用项目 MinimalAPI/UE_API 约定：generated.h 是最后 include，之后定义当前模块 `UE_API` 别名，文件末 undef；必要跨模块方法和 RPC `_Implementation` 导出不能遗漏。确认目标文件现有约定和模块名，不机械批量改。
- 项目使用的 cpp 内联 gen.cpp 模式，先查看同模块文件和构建约定；生成文件本身不手工编辑。
- GameFeature 专属 GameplayTag 在大类下包含玩法插件名，例如 `Ability.<GameFeatureName>.Shoot`；不要重新组织无关既有 Tag。
- 不重复现有系统；减小实体数量与耦合，但不要为了“少类”让一个类承载输入、模拟、网络、存档、UI 全部职责。

## 验证和交接

按 `../protocol.md` 分别记录 AS 重载、DebugGame 编译/链接、冷启动、资产回读、测试和联机证据。禁止 Live Coding。没有工具/授权则报告缺口，不猜 API，不假称所有测试跑过。

向 lead 交付：需求与职责变更、任务文件/CL、准确 diff、配置资产、验证与失败日志、未覆盖项。收到 review/codeformat 后仅做有证据的定向修复，最多两轮后明确剩余问题。
