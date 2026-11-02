# 领域测试

实现使用同一 World 内的动态 Level 实例，保留参战 Pawn。协调与网络桥接位于 ShinjukuShowdownRuntime，技能编排位于 ShinjukuShowdown/Script/Domain。领域专用 ADomainEntryPoint 不参与 PlayerStart 选择。

## 原生类型加载

YanGame 主模块在 Default 阶段通过 FModuleManager 显式加载 ShinjukuShowdownRuntime，并在 Build.cs 的 DynamicallyLoadedModuleNames 声明该依赖，使领域类型先于 AngelScript 的 PostDefault 绑定与首次编译可用。ShinjukuShowdown 保持 ExplicitlyLoaded 和 Registered 初始状态；这里只提前加载 C++ 代码，组件注入、能力授予和停用清理仍由 GameFeature Action 管理。Runtime 模块的 StartupModule 不应加载依赖 AS 类的玩法资产。

原生 Domain 类、结构体、枚举与动态委托的旧 /Script/YanGameplay 路径由 DefaultEngine.ini 的精确 CoreRedirects 转向 /Script/ShinjukuShowdownRuntime。已有 Blueprint、DataAsset 和地图可通过重定向加载；资产保存回读、首次启动 AS 编译和打包仍需分别验证。

## 测试入口

在地图的 Experience 选择入口使用以下 PrimaryAsset：

- `ModularExperienceDefinition:Experience_Domain_Gojo`：E 开启 Gojo 前摇。
- `ModularExperienceDefinition:Experience_Domain_Sukuna`：Q 开启 Sukuna 前摇。
- `ModularExperienceDefinition:Experience_Domain_GojoSukuna`：两种前摇入口均授予；两名测试玩家分别按 E、Q。

资产位于 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion/`。测试 Experience 注入领域协调组件和两队分配组件。对抗测试的默认外观使用 Gojo PawnData；E/Q 用于明确选择测试的领域身份，不自动切换英雄外观。

默认匹配距离 2000 cm，前摇 3 秒。领域成功后将展开者的 `UAttribute_JujutsuSorcerer.Domain` 初始化为 100，资源降至零时结束，不再按固定秒数结束。对抗时初始化双方资源，任意一方归零即结束整个对抗。消耗速度由另外配置的 GameplayEffect 决定，当前未添加自动消耗。

使用至少三名玩家检查：一人留在原场景，两人先后开启不同前摇；两次前摇重叠且在匹配范围内时进入对抗，否则前摇完成后选择范围内最近的可伤害敌人进入普通领域。没有有效目标时不展开。

## 配置

- 前摇蓝图配置 PreparationEffect、HeroTag、ExpansionAbility、PreparationDuration，以及本地 CameraMotion、PreparationVFX、PreparationSound。
- `ULevelInstanceDefinition` 是普通 DataAsset，只配置 `ExteriorLevel` 和可为空的 `InteriorLevel`。外部实例以展开时服务器角色的脚底为中心，保留角色朝向，缩放为 1，不配置额外偏移。项目 Pawn 使用胶囊底部（组件中心减去组件 UpVector × 实时缩放半高），随胶囊缩放和蹲伏尺寸变化；空中展开使用当时脚底，不投影到地面。非胶囊 Pawn 回退到 Actor 位置。不包含 GAS 或 Experience 会话逻辑。
- `DA_LevelInstance_Gojo`：原地图加载 `L_DomainExterior_Gojo`，双方进入远处的 `L_Domain_Gojo`；结束后回到 Gojo 外部实例指定点。
- `DA_LevelInstance_Sukuna`：只加载 `L_DomainExterior_Sukuna`，双方留在原场景，结束不传送。
- 对抗 Ability 的 `LevelDefinition` 引用 Gojo，`TargetLevelDefinition` 引用 Sukuna。加载双方外部实例，双方进入 Gojo 内部领域并回到 Gojo 外部实例。Self 固定为 Gojo，Target 固定为 Sukuna。
- Domain 还配置 `DomainAttribute`、Instant `InitializeDomainEffect` 和四组 GameplayEffect。`GE_InitializeDomain` 将 `Domain` Override 为 100；三份测试 AbilitySet 均授予共享术师 AttributeSet。四组效果仍为空，等待具体数值规则。
- `BP_DomainExpansionComponent` 配置对抗能力、匹配距离和实例间距。内部地图的两个 `ADomainEntryPoint` 表示进入点；Gojo 外部地图的两个同类 Actor 表示返回点。`ParticipantIndex` 分别为 0、1，不参与全局 PlayerStart 选择。
- 当前地图、CameraShake、特效和声音是流程测试占位资源，应替换为正式领域资源。
- 外部占位地图的视觉网格使用 `NoCollision`，无地板；不替换主地图已有地形或碰撞。正式 Gojo 外壳卸载后，返回点下方仍需有原地图地面。旧的 `L_Domain_Sukuna`、`L_Domain_GojoSukuna` 不再被测试 Ability 引用。

## 生命周期与边界

每个会话可以有 Self 外部、Target 外部、Self 内部三个实例。服务器为每个实例分配一致的包名与 Transform；外部实例发给所有当前玩家并补发给后加入者，内部实例只发给参战双方。加载成功并完成所需传送后初始化领域资源并施加进入效果。

内部领域的返回位置取自 Gojo 外部实例，并通过 World Partition 流送源保留附近区域。确认服务器和客户端返回后请求卸载会话全部实例。宿傩结束时保持当前位置。过渡期间暂时忽略移动输入；属性监听在结束时解绑。取消、加载失败、死亡和断线进入清理流程；返回失败时保留领域碰撞并重试。

世界仍运行时，GameFeature 请求移除协调组件会延迟 `DestroyComponent`，停止新展开并让所有会话先完成返回。双方客户端确认后才卸载实例并真正销毁组件。返回期间释放原组件名称，允许 GameFeature 重新注入新组件；会话 ID 在服务器进程内唯一，客户端确认仍能路由到等待返回的旧组件。世界整体退出时按正常 EndPlay 释放资源。

进入内部领域后，新施加的 GAS 效果通过会话边界过滤；原地宿傩领域保持与原场景玩家交互。其他目标选择逻辑可调用 CanInteract。此过滤不追溯已经生效的周期 GE，也不覆盖绕开 GAS 的伤害、全局音频或自定义网络相关性规则。后续接入这些机制时仍需使用相同的会话边界。

## 已执行验证

- Domain 模块迁移后的 `YanGameEditor Win64 Development` 增量构建通过，包含 UHT、编译和 DLL 链接。迁移前快照对比确认领域实现和既有测试逐字节不变；原生类型使用 11 条精确重定向。此项仅验证静态源码与构建，未启动编辑器，尚未验证迁移后的首次 AS 编译、资产加载、自动化、PIE 或打包。构建日志与静态核对结果位于 `Saved/DomainModuleMigration/`。
- 双 Level 配置、多实例流程与共享术师 AttributeSet 的 `YanGameEditor Win64 Development` 增量构建通过；后续交互过滤、资源初始化检查和测试通过 Live Coding 编译。新开编辑器中的 AS 类加载正常。
- 组件延迟销毁修复通过 Live Coding 编译。当前已加载模块的 `YanGame.*` 共 23 项，22 项通过；领域的 PreparationBoundaries、ResourceLifecycle、ComponentRemovalReturnsPlayers 均通过。新增移除测试验证返回双方、保留实例等待双方客户端确认、确认后卸载和销毁。既有 `YanGame.Mover.RadialAttraction.LockLifecycle` 因“未配置模式名称时不切换”断言失败，未修改其实现。
- 三份领域 Ability 与初始化 GE 已统一引用 `UAttribute_JujutsuSorcerer.Domain`，保存、重载后核对真实属性路径及 Override 100。结果在 `Saved/DomainAttributeMigrationVerification.json`。生成和校验脚本使用正确名称。
- 之前的 23 资产完整预设回读结果保存在 `Saved/DomainAssetVerification.json`。本轮全量预设校验在 Gojo 的 TargetLevelDefinition 检查处失败：当前资产指向 Gojo，原预设要求为空；保留这项现有用户配置，本轮四个资产的属性专项回读通过。此前地图落点、外部 NoCollision 与 Experience 注册验证不代表本轮重新验证。
- 尚未执行三客户端 PIE、断线/死亡联机流程和完整打包验证。独立 Review 仍待处理。

重建测试资产使用 Scripts/create_domain_test_assets.py；回读检查使用 Scripts/verify_domain_assets.py。涉及关卡切换或 Package 重载的 Python 应在编辑器正常 Tick 中执行。
