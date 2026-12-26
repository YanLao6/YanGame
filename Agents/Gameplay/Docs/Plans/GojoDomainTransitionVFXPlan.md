# 五条悟领域展开开场与结束过渡演出设计方案

## 1. 目标与现状索引

目标：升级五条悟单人领域展开（`GA_DomainExpansion_Gojo`）的**开场（刚开时）**与**结束（返程时）**视觉过渡演出，保留现有无量空处天空盒内景（`L_Domain_UnlimitedVoid`）、主世界外部黑球结界（`L_DomainExterior_Gojo`）与必中禁锢玩法，建立**开场/结束共用同一套管线**的数据驱动过渡演出机制：

1. **统一时序**：先出现黑色阴影氛围滤镜 → 延迟 `0.3s` 后在角色脑后 `5m`（World 水平方向）播放对应粒子特效 → 核心演出结束后自然衔接进入内景 / 返回主世界并淡出滤镜。
2. **刚开时（Open）**：黑色阴影氛围滤镜 + 角色胶囊体顶部后方 `5m` 水平方向白色爆发放射光斑粒子（含底部微光与暗影底衬），并在粒子生成同一帧同步单次播放领域展开音效（`SW_Domain_Gojo_OpenBurst`）。
3. **结束时（Close）**：黑色阴影氛围滤镜 + 角色脑后 `5m` 水平方向蓝白 X 形星空裂隙粒子（含分叉细纹、内部星云星点与暗影底衬）。
4. **可见范围**：黑色阴影氛围滤镜仅对**领域参与者**生效；两套粒子特效**多人同步全员可见**。
5. **配置范围**：本次默认启用在 `GA_DomainExpansion_Gojo`，通过 `FDomainRuleConfig` 数据配置保留复用到 `GA_DomainAdversarial_GojoSukuna` 的能力。

现有核心代码索引：
- [DomainExpansionTypes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionTypes.h)
- [DomainExpansionComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionComponent.h) / [DomainExpansionComponent.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Domain/DomainExpansionComponent.cpp)
- [DomainExpansionClientComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionClientComponent.h)

---

## 2. 总体时序与状态流转

```mermaid
sequenceDiagram
    participant Srv as UDomainExpansionComponent (Server)
    participant Part as 参与者 ClientComponent
    participant Spec as 观战者 ClientComponent

    Note over Srv,Spec: 【刚开时 Open】前摇结束 -> BeginDomain
    Srv->>Srv: 计算施术者脑后 5m 水平位姿 OpenTransform<br/>记录 OpenTransitionReadyTime = Now + 0.3s + 0.85s
    Srv->>Part: ClientPlayTransitionStage(Open, Config, OpenTransform, bApplyFilter=true)
    Srv->>Spec: ClientPlayTransitionStage(Open, Config, OpenTransform, bApplyFilter=false)
    Part->>Part: t=0.00s 启动 UDomainShadowFilterCameraModifier（黑影滤镜淡入）
    Part->>Part: t=0.30s 于 OpenTransform 生成 NS_Domain_Gojo_OpenBurst（白爆）并单次播放 SW_Domain_Gojo_OpenBurst
    Spec->>Spec: t=0.30s 于 OpenTransform 生成 NS_Domain_Gojo_OpenBurst（同步可见）并单次播放空间音效
    Srv->>Srv: 关卡就绪且 Now >= OpenTransitionReadyTime -> 传送进 L_Domain_UnlimitedVoid
    Srv->>Srv: 双方抵达内景（ActivateSession）后再于主世界流送生成黑球结界（Slot 0）并同步全员
    Part->>Part: 抵达内景后黑影滤镜按 Hold+FadeOut 平滑淡出

    Note over Srv,Spec: 【结束时 Close】Domain 归零 / 结束 -> StartReturn
    Srv->>Srv: 解除禁锢、坍塌黑球碰撞，立即执行 ReturnPawn 将角色送出独立内景回到主世界
    Srv->>Srv: 检测到已回到主世界后，计算角色主世界脑后 5m 水平位姿 MainWorldCloseTransform<br/>记录 ClosePresentationEndTime = Now + 0.3s + 0.85s
    Srv->>Part: ClientPlayTransitionStage(Close, Config, MainWorldCloseTransform, bApplyFilter=true)
    Srv->>Spec: ClientPlayTransitionStage(Close, Config, MainWorldCloseTransform, bApplyFilter=false)
    Part->>Part: t=0.00s 启动 UDomainShadowFilterCameraModifier（黑影滤镜淡入）
    Part->>Part: t=0.30s 于主世界脑后 5m 生成 NS_Domain_Gojo_EndRift（蓝白 X 星空裂隙）
    Spec->>Spec: t=0.30s 于主世界同一脑后 5m 位姿生成 NS_Domain_Gojo_EndRift（同步可见）
    Srv->>Srv: Now >= ClosePresentationEndTime 且返程确认完成 -> 卸载流送关卡、解锁移动并结束会话
    Part->>Part: 演出结束时黑影滤镜按 Hold+FadeOut 平滑淡出
```

---

## 3. 类与结构体职责设计（C++ 与编辑器边界）

### 3.1 C++ 层（全部逻辑、几何计算、时序与本地后处理驱动，零硬编码 ObjectPath）

| 类型 / 文件 | 职责边界 |
|---|---|
| `EDomainTransitionStage` / `FDomainTransitionStageConfig` (`Public/Domain/DomainExpansionTypes.h`) | 统一抽象单个过渡阶段（`Open` / `Close`）的数据配置：启用开关 `bEnabled`、黑影滤镜后处理材质 `ShadowFilterMaterial`、粒子系统 `ParticleSystem`、同步单次音效 `ParticleSound` 与音量倍率 `SoundVolumeMultiplier`、胶囊体顶部后方水平距离 `BehindHeadDistanceCm`（默认 `500cm`）与竖直微调 `VerticalOffsetCm`、粒子延迟 `ParticleDelaySeconds`（默认 `0.3s`）、滤镜淡入/保持/淡出时长、粒子后等待切场时长 `PostParticleTransitionDelay`、阴影压暗与暗角强度及粒子缩放倍率。挂接于 `FDomainRuleConfig` 的 `OpenPresentation` 与 `ClosePresentation`。 |
| `UDomainShadowFilterCameraModifier` (`Public/Domain/DomainShadowFilterCameraModifier.h/.cpp`) | 轻量 `UCameraModifier` 子类，挂载于参与者本端 `APlayerCameraManager`（经 `AGameplayCamerasPlayerCameraManager::ApplyCameraModifiers` 自动生效，天然按玩家隔离且不与场景 `PostProcessVolume` 冲突）。负责驱动 `FadeIn -> Hold -> FadeOut` 曲线，动态创建 `UMaterialInstanceDynamic` 推送 `ShadowIntensity` 标量并叠加 `FPostProcessSettings`（WeightedBlendables + VignetteIntensity + 适度 Bloom 增强），淡出完毕或组件 `EndPlay` 时自动注销清理。 |
| `UDomainExpansionClientComponent` (`Public/Domain/DomainExpansionClientComponent.h/.cpp`) | 升级客户端同步通道：新增统一 Client RPC `ClientPlayTransitionStage(SessionId, Stage, Config, SpawnTransform, bApplyShadowFilter)` 与 `ClientStopShadowFilter(bImmediate)`。同一套流程处理开场与结束：① 若 `bApplyShadowFilter` 为真，立即激活/刷新 `UDomainShadowFilterCameraModifier`；② 登记待触发粒子与单次音效队列，经过 `ParticleDelaySeconds`（`0.3s`）后在 `SpawnTransform` 生成 `UNiagaraComponent`（AutoDestroy）并同步单次播放 `ParticleSound`（参与者以非 UI 2D 播放防止进出独立关卡瞬移被距离衰减截断，观战者按世界位置播放），同时记录活跃引用以便异常退出清理。 |
| `UDomainExpansionComponent` (`Public/Domain/DomainExpansionComponent.h` / `Private/Domain/DomainExpansionComponent.cpp` / `Private/Domain/DomainExpansionTransition.cpp`) | ① 提供可单测的纯几何计算函数：`ComputeBehindHeadHorizontalTransform`（脑后 5m 水平位姿）、`ComputeInteriorEntryTransforms`（按展开前双方主世界相对站位与朝向平移映射进独立内景中心）与 `ComputeMainWorldReturnTransforms`（按离开领域前双方内景当前站位与朝向逆映射回主世界，含安全半径收敛、防穿墙扫掠与贴地修正）；② 统一调度 `TriggerTransitionStage(Session, Stage)`，按参与者/观战者差异化下发 `ClientPlayTransitionStage`（共享主世界脑后水平位姿），并在配置启用时接管原有 `StartCameraFade`；③ 开场在进入内景前按门控时间推进传送，结束时先按内景当前站位/朝向逆映射并执行 `ReturnPawn` 离开独立关卡回到主世界，落地确认后于 `TryTriggerPostReturnClosePresentation` 触发结束黑影滤镜与 0.3s 延迟脑后粒子，待演出完成再收尾卸载（紧急销毁时不阻塞返程）。 |

### 3.2 编辑器资产配置层（纯 Data / Material / Texture / Niagara，零蓝图节点逻辑）

所有资产均放置在 `/ShinjukuShowdown/Environment/DomainExpansion/Gojo/VFX/`：

1. **黑色阴影氛围后处理滤镜**：
   - `M_PP_Domain_GojoShadowFilter`（`PostProcess` 域，`BL_SceneColorAfterTonemapping`）：结合径向暗角、柔和暗影边缘与高亮/冷蓝自发光保护，将周边环境压暗为浓重黑色阴影氛围且不受自动曝光反向拉亮，同时让高自发光粒子（白爆与蓝白星空裂隙）穿透高亮呈现。
   - `MI_PP_Domain_GojoShadowFilter`：可调参数实例（`ShadowIntensity`、`VignettePower`、`DarknessFloor`、`EmissivePreserveMin/Max`）。
2. **刚开粒子特效（对应图 1）**：
   - `T_VFX_Gojo_OpenBurstMask`（高分辨率程序化放射锯齿墨渍爆裂贴图）
   - `M_VFX_Gojo_OpenBurst`（Translucent Unlit，Two-Sided，高 HDR 纯白核心 + 锐利放射毛刺）与 `M_VFX_Gojo_DarkShadowSmoke`（深黑氛围底衬烟雾）
   - `NS_Domain_Gojo_OpenBurst`（多层发射器：① 中心锯齿耀白爆裂光团；② 360° 放射拉伸锐利白光束；③ 高速飞溅白光微尘粒子；④ 外围深黑暗影烟雾衬底；⑤ 短暂冷白点光源照亮下方地面）。
3. **结束粒子特效（对应图 2）**：
   - `T_VFX_Gojo_EndRiftMask`（2048×2048 多通道分形 X 形裂隙 + 树枝细纹 + 边缘描边 + 撕裂进度梯度贴图）与 `T_VFX_Gojo_EndRiftCosmos`（深蓝/青白星云与星点贴图）
   - `M_VFX_Gojo_EndRift`（Translucent Unlit，Two-Sided，按 `CrackProgress` 动态撕开/闭合，裂隙内部以视差 UV 透出深蓝青白星空并带边缘微光）
   - `NS_Domain_Gojo_EndRift`（多层发射器：① 面向水平前方的双面大尺寸 X 形星空裂隙主面片；② 沿裂隙轴线闪烁飘散的青白星芒粒子；③ 深黑虚空暗影衬底）。
4. **开场单次音效**：
   - `/ShinjukuShowdown/Environment/DomainExpansion/Gojo/Audio/SW_Domain_Gojo_OpenBurst`（由 `Docs/assets/jjk_33.flac` 的 `9.89s–12.50s` 单次展开爆发片段裁剪并经 `-16.0 LUFS / -1.6 dBTP` 标准化导入，`bLooping = false`，时长 `2.61s`）。
5. **GA 数据配置**：
   - 在 `GA_DomainExpansion_Gojo` 的 `Domain.Rules.OpenPresentation` 与 `Domain.Rules.ClosePresentation` 中分别绑定上述滤镜与两套 Niagara 资产（`BehindHeadDistanceCm = 500.0`、`ParticleDelaySeconds = 0.3`、`bEnabled = true`），并在 `OpenPresentation.ParticleSound` 中绑定 `SW_Domain_Gojo_OpenBurst`。

---

## 4. 视角与边界注意事项

1. **视角提示**：当前 `CR_Shot_DomainExpansion` 为角色背后向前看（`BoomOffset = (-290, 0, 70)`），且常规第一人称/第三人称镜头朝向角色前方；将粒子固定生成在**角色脑后 5m 水平方向**时，对手、主世界观战者或正面镜头会直面脑后特效，而五条悟本人若保持背向镜头朝前看，脑后 5m 位于其相机背后。本方案严格遵守“角色脑后 5m（World 水平方向）”的定位要求，不擅自修改镜头；如需在开场/结束演出期间为五条悟增加临时正面特写运镜，可在 `FDomainTransitionStageConfig` 预留可选相机 Shot 标签或后续补充。
2. **Listen Server 防重复生成**：粒子完全由 `ClientPlayTransitionStage` 在各客户端本地 World 生成一次（Listen Server 主机端本地 PC 仅执行一次客户端本地分支），不额外在服务端生成视觉粒子。
3. **异常退出零残留**：`UDomainExpansionClientComponent::EndPlay` 及会话异常取消时必定销毁待播定时器/粒子引用并注销 `UDomainShadowFilterCameraModifier`，防止黑影滤镜卡死残留。

---

## 5. TDD 与验证计划

1. **自动化单元测试（先红后绿，扩展 `DomainExpansionTest.cpp`）**：
   - `YanGame.Domain.BehindHeadTransformCalculation`：校验任意 Pitch/Roll/Yaw 下，脑后 5m 定位严格保持 World 水平距离 `500cm`、高度对齐头部、`Pitch = Roll = 0`。
   - `YanGame.Domain.TransitionStageUnifiedTiming`：校验 `Open` 与 `Close` 均按同一流程执行——`t=0` 立即激活黑影滤镜，`< 0.3s` 不提前生成粒子、`>= 0.3s` 准时触发粒子生成，且服务端按演出门控时间推进切场、紧急销毁不阻塞返程。
   - `YanGame.Domain.ShadowFilterModifierLifecycle`：校验 `UDomainShadowFilterCameraModifier` 的 `FadeIn -> Hold -> FadeOut` 权重曲线、材质参数更新以及 `EndPlay`/禁用后的彻底清理。
2. **编译与资产验证**：
   - 校验 `YanGameEditor Win64 Development` 编译零报错；运行 `YanGame.Domain.*` 全部测试通过。
   - 在编辑器中通过 Unreal MCP 校验资产属性、`AssetToolset.ValidateAssets`、并对两套 Niagara 特效和后处理滤镜进行实际渲染截图核验视觉效果是否贴合参考图。
3. **PIE 验收交由用户执行**（附单人/双人测试步骤清单）。
