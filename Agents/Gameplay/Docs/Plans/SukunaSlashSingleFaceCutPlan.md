# 宿傩斩击（SukunaSlash）单面断连与切面滑离辅助方案

## 1. 目标与根因

在 `L_SukunaSlash_Test` 中，现有 `ExecuteConnectionCutOnProxy_Internal` 在单面断边后额外调用 `ReleaseSeamInterlockChipsInCluster`（剥离动态侧整层切缝碎块并切断其全部剩余连接），导致切缝处碎块**上下两道连接均被断开**并爆散成夹层碎屑，破坏一刀两断的斩击观感。

本次改造目标（已与用户确认）：
1. **严格单面断连**：彻底移除双面碎块剥离，仅断开跨过有界切面的单侧 `ConnectivityEdges`。
2. **孤立单块边界凸粒自动归并**：当 3D Voronoi 切面产生 $> 2$ 个连通岛且出现无同侧邻居的孤立 1 块非锚定凸粒时，在构图阶段还原其到单一最大相邻多碎块岛的候选边，保证一刀干净裂为完整大块（0 碎粒、绝不桥接主岛、绝不将锚定块并入动态岛）。
3. **Chaos 物理线程 `ContactModification` 切面滑离辅助**：替代原剥离策略，解决 3D Voronoi 凹凸齿面燕尾榫互锁；仅在刚分裂出的兄弟集群对之间提供短暂无摩擦切面滑离窗口，支持服务端与客户端一致复现及物理回滚安全。
4. **保持现有 `GC_*` 资产不变**：本次仅改动 C++ 逻辑与 `UChaosDestructionProfile` 配置。

## 2. 核心类与结构体职责

| 符号 | 文件 | 职责 |
|---|---|---|
| `UChaosDestructionProfile` | [ChaosDestructionProfile.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/ChaosDestructionProfile.h) | 新增 `SeamSlideAssistDuration`（默认 `0.85s`）与 `SeamSupportNormalMinDot`（默认 `0.25`），控制刚切开兄弟集群的切面滑离辅助窗口时长与承托接触法线阈值。 |
| `FChaosSlashSlidePairRegistry` / `FChaosSlashSlideContactModifier` | [ChaosSlashDestructionSubsystem.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/SukunaSlash/ChaosSlashDestructionSubsystem.cpp) | 内部物理线程组件：`FChaosSlashSlideContactModifier` 继承 `Chaos::TSimCallbackObject`（启用 `ESimCallbackOptions::ContactModification`），经共享线程安全 `FChaosSlashSlidePairRegistry` 按 `Chaos::FUniqueIdx` 无序对索引活跃兄弟集群（零原始指针悬空风险）；窗口期内禁用侧向/倒钩齿面接触点，将承托接触点法线对齐至数学切面法线、关闭摩擦并钳制齿面穿插上弹（`TargetPhi`），兼顾防穿模与丝滑滑离，保留回滚窗口内的条目以兼容 Rewind/Resim。 |
| `UChaosSlashDestructionSubsystem` | [ChaosSlashDestructionSubsystem.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/ChaosSlashDestructionSubsystem.h) | 新增纯静态构图过滤函数 `FilterIsolatedBoundarySlivers`；移除 `ReleaseSeamInterlockChipsInCluster`；管理 `SlideContactModifier` 与 `SlidePairRegistry` 的延迟注册与 `Deinitialize` 安全反注册；服务端切割与客户端 `ApplyReplicatedConnectionCutToComponent` 分裂出新兄弟集群后统一注册切面滑离对。 |

## 3. TDD 与验证清单

在 [SukunaSlashTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/SukunaSlashTest.cpp) 先行补充并收紧断言再实现：
1. `FilterIsolatedBoundarySlivers` 单元测试：
   - 正常两主岛 + 1 个孤立 1 块非锚定凸粒 → 仅还原凸粒与所属相邻主岛的边，两主岛保持断开且无孤立单块；
   - 仅 2 块或切完仅 2 个岛（切掉 1 块顶部尖角）→ 不误归并，保留正常切离；
   - 锚定单块孤立节点 → 绝不并入非锚定动态主岛，避免误锁死动态大块；
   - 孤立块同时邻接多个主岛的极端图 → 仅并入单一主岛，绝不桥接两主岛。
2. `ChaosRealFractureE2E` 严格化验收：
   - 柱子横斩一刀后 60 帧：`ActiveDynamicSoloLeaves == 0`（零双面断连碎屑）、`ActiveDynamicMultiChunkClusters == 1`、`ActiveKinematicClusters == 1`，且动态上半截在无剥离条件下真实滑移/下落（位移与速度显著，未发生燕尾榫悬空卡死）；
   - 客户端精确断边重放同样满足 `ActiveDynamicSoloLeaves == 0` 且动态上半截顺畅滑移；
   - 第二刀递归切割动态上半截依然干净分裂；
   - 60m 大墙未切穿一刀零碎块 + 留斩痕；均匀缩放墙体斜切墙角 `ActiveDynamicSoloLeaves == 0` 且完整动态墙角顺畅滑落。
3. `ChaosResimSafety`：保持全绿（含带 `ContactModification` 滑离辅助时的物理回滚安全校验）。
4. 编辑器资源同步与编译验证：关闭/LiveCoding 构建 `YanGameEditor Win64 Development` → 运行 `StartsWith:YanGame.ShinjukuShowdown.SukunaSlash` 自动化测试全绿 → 更新 `DA_ChaosDestructionProfile_Tochomae` 与 `.rulesync/skills/ue-gameplaydev-rule/SKILL.md` 并核对 `p4.exe diff` 行尾。
