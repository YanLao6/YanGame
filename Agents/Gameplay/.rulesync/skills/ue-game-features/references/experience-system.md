# YanGame Experience 与 GameFeature 资产扫描

本项目的 Experience 实现在 `Plugins/ModularGameplayExperiences`。开始处理资产前，核对当前源码、`Config/DefaultGame.ini`、目标插件的 `UGameFeatureData` 与相关资产。以下是项目职责和配置位置，不是创建另一套 Experience 框架的模板。

## 类型与职责

| 项目类型 | 职责 |
|---|---|
| `UModularExperienceDefinition` | 定义 `GameFeaturesToEnable`、`DefaultPawnData`、`ActionSets` 和内联 `Actions`；当前项目将其作为 Blueprint 类 PrimaryAsset 扫描。 |
| `UModularExperienceActionSet` | 复用 `Actions` 和 `GameFeaturesToEnable`；当前项目将其作为数据资产扫描。 |
| `UModularUserFacingExperienceDefinition` | 保存 `MapID`、`ExperienceID`、会话和前端展示数据；当前项目将其作为数据资产扫描。 |
| `AModularExperienceGameMode` | 从 URL、命令行、WorldSettings 等来源选择 `FPrimaryAssetId`，通过 AssetManager 核对是否存在。 |
| `UModularExperienceComponent` | 根据 PrimaryAssetId 取得 Experience、加载 Asset Bundle、收集并激活功能插件，随后通知依赖者。 |
| `UGameFeatureData` | 保存功能插件的 `Actions` 和该插件自有 PrimaryAsset 的 `PrimaryAssetTypesToScan`。 |

## 扫描路径归属

- 项目核心资产的扫描路径保留在 `Config/DefaultGame.ini` 的 `[/Script/Engine.AssetManagerSettings]`。当前配置包含 `/YanGameCore/Experiences/ExperienceDefinitions`、`/YanGameCore/Experiences/ActionSets`、`/YanGameCore/Experiences/UserFacingExperiences`，以及核心前端 Experience 路径。修改前核对实时配置。
- `Plugins/GameFeatures/<Feature>/Content` 内的 Experience、ActionSet、UserFacingExperience 扫描路径配置在该功能插件的同名 `UGameFeatureData.PrimaryAssetTypesToScan`，路径限制在其插件挂载点。不要为了扫描功能插件资产向项目级 `PrimaryAssetTypesToScan` 添加该插件的目录。
- 每个实际存在的类型单独配置：`ModularExperienceDefinition` 对应 `/Script/ModularGameplayExperiences.ModularExperienceDefinition`，`bHasBlueprintClasses=true`；`ModularExperienceActionSet` 对应同名项目类，`bHasBlueprintClasses=false`；`ModularUserFacingExperienceDefinition` 对应同名项目类，`bHasBlueprintClasses=false`。均按实际用途检查 `bIsEditorOnly=false`、扫描目录、递归规则与 CookRule。Blueprint 类与数据资产的标志不能互换。
- 例如 ShinjukuShowdown 的 Experience 在 `/ShinjukuShowdown/Experiences/ExperienceDefinitions`，ActionSet 在 `/ShinjukuShowdown/Experiences/ActionSets`，UserFacingExperience 在 `/ShinjukuShowdown/Experiences/UserFacingExperiences`。这些是磁盘布局推得的目标扫描目录，不能当成已回读的 `UGameFeatureData` 设置。
- 引擎的 `UGameFeaturesSubsystem::AddGameFeatureToAssetManager` 在功能注册时读取 `GetPrimaryAssetTypesToScan()`，规范路径后调用 `ScanPathsForPrimaryAssets`；注销时对应移除。`FixPluginPackagePath` 只对非有效长包名补插件根路径，因此配置时优先使用明确的 `/插件名/...` 完整包路径。若项目级配置已有同一 PrimaryAssetType，引擎可复用其类型规则，因此新增扫描路径与修改该类型 CookRule 是不同的操作。

## 配置和排错顺序

1. 先确认目标资产的真实类型、插件挂载点和 `UGameFeatureData` 中每个类型的扫描字段。二进制 `.uasset` 的文件名仅能证明文件存在，不能证明资产属性或注册结果。
2. 确认 GameFeature 达到至少 `Registered`，再检查 `GetPrimaryAssetData(PrimaryAssetId)` 或 `GetPrimaryAssetPath(PrimaryAssetId)` 能否解析。项目代码通过这些 API 选择并加载 Experience；资产存在于磁盘不代表已登记为 PrimaryAsset。
3. 创建或修改 `UGameFeatureData`、Experience、ActionSet、UserFacingExperience 时，先保存被引用资产，再保存引用方；重新加载或重开后回读资产和 PrimaryAssetId。编辑器同会话写入成功不能证明磁盘持久化。
4. 若加载后仍缺少玩法，核对 `GameFeaturesToEnable`、ActionSet 依赖、Action 的接收 Actor 类、`DefaultPawnData`、输入资产以及实际运行时状态。分别报告静态配置、资产回读和运行验证。

## Live Unreal MCP 配置排错要点

- **WorldSettings 上的 `DefaultGameplayExperience` 等关卡级属性必须为 `EditAnywhere`**：`AModularWorldSettings` 存在于每个关卡的独立实例中，若误标为 `EditDefaultsOnly`，`ObjectToolset.SetProperties` 与 UE Python `set_editor_property` 均会以 `cannot be edited on instances` 拒绝修改（仅 Slate WorldSettings 面板有特例放行）。保持其为 `EditAnywhere` 才能通过 MCP 稳定写入。
- **UE 5.8 `UInputMappingContext` 的按键映射字段为 `DefaultKeyMappings.mappings`**（而非旧版空的 `Mappings`）。通过 `ObjectToolset.SetProperties` 替换数组且元素数发生变化时，必须先写入 `[]` 清空再写入完整新列表，否则工具会因插入点歧义拒绝写入。
- **不要将 `AssetToolset.Duplicate` 与其他写入/保存工具并发调用**：`Duplicate` 会占用编辑器 SlowTask，并发调用会返回 `running a slow task`；应先串行完成复制，再批量执行 `SetProperties` / `SaveAsset`。

编辑器资产操作遵循本项目授权和 Unreal MCP 的实时 tool schema；此文档不要求为修改 skill 启动编辑器或更改资产。
