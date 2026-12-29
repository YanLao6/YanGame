# 宿傩斩击（SukunaSlash）Chaos 局部断连改造方案

## 1. 问题与目标

在 `L_SukunaSlash_Test` 中单次斩击会把目标整体切碎成满地散块，根因如下：

1. **休眠清理自动崩碎内部集群**：全部 65 个 `GC_*` 资产同时开启 `bRemoveOnMaxSleep = true` 与 `bAutomaticCrumblePartialClusters = true`，UE6 `UGeometryCollectionComponent::IncrementSleepTimer` 对动态内部集群无视休眠时间、下一帧即调用 `BreakClusters_External` 彻底震碎整块。
2. **伤害传播引发连锁爆裂**：`GC_*` 资产开启 `DamagePropagationData.bEnabled = true`（`BreakDamagePropagationFactor = 1.0`），配合 `2500~12000` 外部应力与 `[500, 250, 100]` 低阈值沿连接图多跳扩散。
3. **破坏方式与范围过宽**：[ChaosSlashDestructionSubsystem.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/SukunaSlash/ChaosSlashDestructionSubsystem.cpp) 此前对薄盒与 `DirectHitRadius` 覆盖碎块直接施加 `ExternalStrain` 炸散碎块，且叠加宽盒 `Overlap` 误伤相邻物体；`GA_SukunaSlash` 满蓄力宽深达 `2800 × 2400 cm`。

**改造目标（已确认）**：
- **纯断连接 + 累计切割**：仅断开跨过有界切面且交点落入刀面窗口内的 Chaos `ConnectivityEdges`；连通图分裂出 $\ge 2$ 个连通岛时干净分裂为完整内部集群（可递归再切），未切穿时保留已断连接并在入射面留斩痕 Decal，补刀围合/切穿后整块脱落。
- **精准命中与可控范围**：仅切割射线实际命中的可破坏目标（移除宽盒 `Overlap` 误伤），`GA_SukunaSlash` 轻点/满蓄力宽深收紧至 `260×200 cm` ~ `1200×900 cm`。

## 2. 核心 C++ 职责与文件索引

- [SukunaSlashTypes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/SukunaSlashTypes.h)：新增 `FChaosConnectionCutRecord` / `FChaosConnectionCutLog`（`FFastArraySerializer`），复制每次斩击断开的 `(TransformIdxA, TransformIdxB)` 边对及脱离集群初速度参数，保证多人客户端与晚加入重放产生与服务端一致的内部集群（之后由 UE6 原生 `RepDynamicData` 同步各集群刚体位姿）。
- [ChaosDestructionProfile.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/ChaosDestructionProfile.h)：补充 `ConnectionCutEdgePaddingCm`（有界刀面边求交边界容差）与合理化默认滑落/翻滚速度。
- [ChaosDestructibleActor.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/ChaosDestructibleActor.h)：持有并同步 `ConnectionCutLog`；客户端 `PostReplicatedAdd` 与 `BeginPlay` 按序回放精确断边；`SyncDamageDefaultsFromRestCollection()` 运行时强制关闭 `DamagePropagationData.bEnabled`。
- [ChaosSlashDestructionSubsystem.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/ChaosSlashDestructionSubsystem.h)：
  - 提供纯静态几何判定 `DoesConnectionCrossBoundedSlash(...)` 供物理线程与单元测试共用；
  - 在物理线程按活跃顶层集群（遍历 `Parent()` 兼容递归内部集群）仅移除跨切面有界连接边；若形成 $\ge 2$ 个连通岛则调用 `CreateChildrenGeometry_Internal` + `HandleConnectivityOnReleaseClusterParticle` + `UpdateKinematicProperties` + `SetPreObjectStateLowLevel` + `DisableCluster` 干净分裂并为脱离动态集群施加沿切面滑落/分离速度；
  - 若目标未发生集群分裂但有入射命中，经回传回调由 `ASlashScarManager` 在入射面留斩痕 Decal；
  - 移除宽盒 `OverlapMultiByObjectType` 误伤旁邻物体。
- [GameplayAbility_SukunaSlash.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/SukunaSlash/GameplayAbility_SukunaSlash.h)：按实际命中的单个 Actor 分别以其入射距离与精确 `CutDepth` 下发断连斩击，收紧默认宽深（轻点 `260×200 cm`、满蓄力 `1200×900 cm`）。

## 3. 资产修改（经 Live Unreal MCP）

- 批量修改 `/ShinjukuShowdown/Environment/Tochomae/Chaos/` 下全部 65 个 `GC_*` 资产：`bAutomaticCrumblePartialClusters = false`、`DamagePropagationData.bEnabled = false`（保留 `bRemoveOnMaxSleep = true` 仅清理单块小碎屑）。
- 同步更新 `GA_SukunaSlash` 蓝图默认宽深与 `DA_ChaosDestructionProfile_Tochomae` 参数，并执行资产校验与回读确认。

## 4. TDD 与验证清单

在 [SukunaSlashTest.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Tests/SukunaSlashTest.cpp) 先行编写测试再实现：
1. `ConnectionCrossBoundedSlash`：纯几何校验跨面边命中、同侧边不命中、超宽/超深有界截断。
2. `ChaosRealFractureE2E`（升级为完整断连验收）：
   - 柱子/树木横斩一刀后：分裂为极少数完整集群（例如上下 2 块，绝非整柱崩成满地散块），持续步进 60 帧（1 秒）后脱离动态大块依然保持完整不自动崩碎，且底端锚定集群保持静止；
   - 对已脱离的动态大块执行**第二刀递归切割**：干净再裂成更小完整集群；
   - 对四边锚定大墙中段执行未切穿的一刀：仅断开切口连接、不炸碎任何碎块并在 `ASlashScarManager` 留下斩痕 Decal；补刀围合或延长切穿后对应区域整体脱落；
   - 相邻未被射线命中的物体完全不受波及。
3. `ChaosResimSafety`：保持回滚重模拟安全测试全绿（含断连分裂后的动态/锚定内部集群回滚验证）。
