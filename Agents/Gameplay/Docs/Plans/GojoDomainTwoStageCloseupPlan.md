# 五条悟领域展开两段正面特写与台词同步设计方案

## 1. 目标与已确认需求

在五条悟领域展开前摇台词期间实现**两段连贯正面特写**，并与 `jjk_33.flac` 的 `0–4s` 原声台词及后续展开粒子特效精准衔接：

1. **台词音频与前摇节奏**：从 [jjk_33.flac](file:///E:/UnrealEngine/Projecties/YanGame/Docs/assets/jjk_33.flac) 裁剪导入 `0.00s–4.05s` 原声台词（保留原节奏：“領域展開” `0.00–1.11s` + 停顿 + “無量空処” `2.80–4.01s`），前摇总时长 `PreparationDuration = 4.05s`。
2. **两段正面特写占比**：
   - **第 1 段（`0.00s–2.65s`，“领域展开”）**：正面头肩特写，人头与高领占画面竖直高度约 `75%–85%`，居中平视正脸（长焦 `HFOV = 32°`）。
   - **第 2 段（`2.65s` 起，“无量空处”）**：极近双眼特写，仅人物双眼与鼻梁占满 16:9 画面横向宽度约 `85%–90%`（长焦 `HFOV = 18°`），并延续覆盖 `BeginDomain` 后 `0.30s` 的黑影滤镜铺垫期。
3. **动漫硬切与结束时机**：特写 1 → 特写 2 采用 `UPopBlendCameraNode` 0 帧硬切；当 `OpenPresentation` 到达 `ParticleDelaySeconds`（`0.30s`）播放展开粒子特效（`NS_Domain_Gojo_OpenBurst`）与展开音效的同一帧，立即硬切结束特写恢复正常视角。
4. **生效对象**：对施术者五条悟本人（含镜像观战者）与领域范围内（`MatchDistance` 内）敌方目标同步生效，双方共享同一锚定于五条悟头部的机位（`AnchorActor = Caster`），并同步播放前摇台词语音；若前摇被取消或打断，立即停止语音并释放全部特写句柄。

---

## 2. 总体时序流

```mermaid
sequenceDiagram
    participant Caster as 五条悟 (GA_PreDomainExpansion)
    participant Srv as UDomainExpansionComponent (Server)
    participant Target as 范围内敌方目标

    Note over Caster,Target: t = 0.00s 前摇开始（说出“領域展開”）
    Caster->>Srv: RegisterPreparation + StartPreparationPresentation
    Srv->>Caster: PushCameraShot(FaceCloseup, Anchor=Gojo, Pri=120) + ClientPlayPreparationVoice
    Srv->>Target: PushCameraShot(FaceCloseup, Anchor=Gojo, Pri=120) + ClientPlayPreparationVoice

    Note over Caster,Target: t = 2.65s 切入“無量空処”
    Srv->>Caster: PushCameraShot(EyesCloseup, Pri=125) -> Pop(FaceCloseup) [0帧硬切]
    Srv->>Target: PushCameraShot(EyesCloseup, Pri=125) -> Pop(FaceCloseup) [0帧硬切]

    Note over Caster,Target: t = 4.05s 台词结束 -> FinishPreparation -> BeginDomain
    Srv->>Srv: 将活跃 EyesCloseup 句柄无缝交接至 FDomainExpansionSession<br/>OpenCloseupEndTime = Now + 0.30s（开启逐帧 Tick）
    Srv->>Caster: t_open=0.00s 启动黑色阴影滤镜（双眼特写保持中）
    Srv->>Target: t_open=0.00s 启动黑色阴影滤镜（双眼特写保持中）

    Note over Caster,Target: t_open = 0.30s 展开特效播放瞬间
    Srv->>Caster: Pop(EyesCloseup) [0帧硬切恢复正常镜头] + 生成 NS_Domain_Gojo_OpenBurst + 播 SW_Domain_Gojo_OpenBurst
    Srv->>Target: Pop(EyesCloseup) [0帧硬切恢复正常镜头] + 生成 NS_Domain_Gojo_OpenBurst + 播 SW_Domain_Gojo_OpenBurst
```

---

## 3. 类与结构体职责设计（C++ 与编辑器资产边界）

### 3.1 基础相机底座升级（`YanGameCore / YanGameplay`，保持零反向依赖）

| 类型 / 文件 | 职责与改动 |
|---|---|
| `UDirectedShotCameraNode` ([HeroCamera.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameplay/Public/Hero/HeroCamera.h) / [HeroCamera.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameplay/Private/Hero/HeroCamera.cpp)) | 新增可选 `FName AnchorSocketName = NAME_None` 与 `float NearClippingPlane = -1.0f`。开启骨骼锚定时优先读取锚点角色第三人称 `USkeletalMeshComponent` 的对应骨骼/插槽世界位置，同时保持角色水平前向（避免待机微晃导致镜头抖动，且自动适配不同身高/替换角色模型）；若 `NearClippingPlane > 0` 则写入 `CameraPose` 防止近景裁切手印。留空时 100% 兼容既有所有定向特写镜头。 |
| `UCameraAssetAuthoringLibrary` ([CameraAssetAuthoringLibrary.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/YanGameCore/Source/YanGameplay/Public/Camera/CameraAssetAuthoringLibrary.h) / `.cpp`) | 升级 `ApplySmoothTransitions`：当 `BlendTime <= 0.0f` 时装配原生 `UPopBlendCameraNode` 实现真正 0 帧硬切（不再留空回落至 `CameraAsset` 默认 `0.25s` 平滑混合）；扩展 `ConfigureDirectedShotRig` 透传 `AnchorSocketName` 与 `NearClippingPlane`（带默认参数保持兼容）。 |

### 3.2 领域两段特写与台词编排（`ShinjukuShowdownRuntime`）

| 类型 / 文件 | 职责与改动 |
|---|---|
| `DomainGameplayTags` ([DomainGameplayTags.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainGameplayTags.h) / `.cpp`) | 新增两个原生运镜 Tag：`Camera.Shot.ShinjukuShowdown.DomainExpansion.FaceCloseup` 与 `Camera.Shot.ShinjukuShowdown.DomainExpansion.EyesCloseup`。 |
| `FDomainPreparationCloseupStage` / `FDomainPreparationPresentationConfig` / `FDomainActiveCloseupHandle` ([DomainExpansionTypes.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionTypes.h)) | 数据驱动描述前摇多段特写表（`ShotTag`、`StartTimeSeconds`、`PriorityOverride`）、前摇语音（`VoiceSound`、`VoiceVolumeMultiplier`）、是否同步给范围内对手（`bApplyToNearbyTargets`）及是否交接至展开粒子触发瞬间结束（`bHandOffCloseupToOpenVFX`）；在 `FDomainPreparation` 与 `FDomainExpansionSession` 中追踪成对句柄与计时状态。 |
| `UDomainExpansionClientComponent` ([DomainExpansionClientComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionClientComponent.h) / `.cpp`) | 新增 `ClientPlayPreparationVoice` / `ClientStopPreparationVoice` 两个轻量 Client RPC，确保施术者与范围内对手同步播放非 UI 2D 台词并在取消/打断/`EndPlay` 时即刻止音。 |
| `UDomainExpansionComponent` ([DomainExpansionComponent.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/DomainExpansionComponent.h) / `DomainExpansionComponent.cpp` / [DomainExpansionTransition.cpp](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Private/Domain/DomainExpansionTransition.cpp)) | 统一管理前摇两段特写与语音生命周期：① 登记前摇时按 `MatchDistance` 与敌对关系筛出范围内对手，与施术者一起压入第 1 段特写（`AnchorActor = Caster`）并同步播台词；② `TickComponent` 到点无闪烁切换第 2 段特写（先推高优先级新句柄再弹旧句柄）；③ 正常进入 `BeginDomain` 时将活跃特写句柄交接至 Session，开启逐帧 Tick（`0.0f`）在 `Now >= OpenCloseupEndTime`（展开特效生成同帧）精确释放；④ 取消/打断/失败/返程/销毁均强制清理所有句柄与语音，零残留。 |
| `UGameplayAbility_PreDomainExpansion` ([GameplayAbility_DomainExpansion.h](file:///E:/UnrealEngine/Projecties/YanGame/Plugins/GameFeatures/ShinjukuShowdown/Source/ShinjukuShowdownRuntime/Public/Domain/GameplayAbility_DomainExpansion.h) / `.cpp`) | 新增 `PreparationPresentation` 属性并传给 `RegisterPreparation`；配置了 `CloseupStages` 时交由协调器接管双方特写与台词，未配置时保持既有 `CameraShotTag` / `PreparationSound` 路径（兼容宿傩）。 |

### 3.3 编辑器资产与数据配置（零蓝图节点逻辑，无 `YanGameCore` 反向依赖）

1. **台词音频资产**：
   - `/ShinjukuShowdown/Environment/DomainExpansion/Gojo/Audio/SW_Domain_Gojo_VoiceLine`（由 `jjk_33.flac` 的 `0.00s–4.05s` 裁剪，标准化至 `-16 LUFS / -1.5 dBTP`，`bLooping = false`）。
2. **相机资产**（存放于 `/ShinjukuShowdown/Experiences/ExperienceDefinitions/DomainExpansion/Camera/`，基于实测 `B_DefaultPawn_Shinju` / `SKM_Manny` 的 `head` 骨骼坐标计算并经编辑器实拍截图校验微调）：
   - `CR_Shot_Domain_FaceCloseup`：`AnchorSocketName = "head"`、`LocalCameraOffset = (96, 0, 6)`、`LookAtOffset = (0, 0, 6)`、`HFOV = 32°`、`NearClippingPlane = 3.0cm`、`CollisionProbeRadius = 4.0`、`EnterBlendTime = 0.08s`、`ExitBlendTime = 0.0s`（硬切）。
   - `CR_Shot_Domain_EyesCloseup`：`AnchorSocketName = "head"`、`LocalCameraOffset = (48, 0, 8)`、`LookAtOffset = (0, 0, 8)`、`HFOV = 18°`、`NearClippingPlane = 2.5cm`、`CollisionProbeRadius = 0.0`、`EnterBlendTime = 0.0s`（硬切）、`ExitBlendTime = 0.0s`（硬切）。
   - `DA_CameraCatalog_Shinjuku`：复制自 `DA_CameraCatalog_Default` 并注册上述两条运镜（`DefaultLayer = Main`、`ForcedPerspective = ForceThirdPerson`，确保即使角色原本为第一人称也完整显示第三人称头部与双眼）。
   - `CA_HeroCamera_Shinjuku`：基于 `DA_CameraCatalog_Shinjuku` 编译构建。
   - 绑定至 `B_DefaultPawn_Shinju`（`PawnData_Gojo` 与 `PawnData_Sukuna` 共用，自动覆盖五条悟本人及对手视角）。
3. **技能配置**：
   - `GA_PreDomainExpansion_Gojo`：`PreparationDuration = 4.05s`、`PreparationPresentation.VoiceSound = SW_Domain_Gojo_VoiceLine`、`CloseupStages = [(0.0s, FaceCloseup, 120), (2.65s, EyesCloseup, 125)]`、`bApplyToNearbyTargets = true`、`bHandOffCloseupToOpenVFX = true`。

---

## 4. TDD 与视觉验证计划

1. **自动化测试（先补测试再实现）**：
   - `YanGameCore` (`CameraSystemTest.cpp`)：校验 `UDirectedShotCameraNode` 骨骼锚定位置计算、`NearClippingPlane` 输出，以及 `ConfigureDirectedShotRig` 在 `BlendTime = 0` 时装配 `UPopBlendCameraNode`。
   - `ShinjukuShowdownRuntime` (`DomainExpansionTest.cpp` 新增 `YanGame.Domain.TwoStageCloseupAndOpenHandoff`)：覆盖前摇施术者 + 范围内对手同步压入 `FaceCloseup`（范围外不受影响）、`2.65s` 硬切 `EyesCloseup`、`BeginDomain` 无缝交接直至 `t = 0.30s` 展开特效播放瞬间精确回收，以及中途取消时立即回收特写并止音。
2. **编辑器构图实拍校验**：在编辑器中用两套 Rig 实际参数对着 `B_DefaultPawn_Shinju` 渲染预览图，与两张参考图对比人头占比与双眼占比，确认构图准确后再交付 PIE 验收。
