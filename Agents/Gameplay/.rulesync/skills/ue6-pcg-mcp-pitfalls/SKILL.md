---
name: ue6-pcg-mcp-pitfalls
description: >-
  UE6 + UnrealMCP (PCGToolset / EditorToolset) 实测踩坑与正确写法速查：Slow Task 串行约束、
  UE6 Static Mesh Spawner 的 FInstancedStruct meshSelector 与碰撞配置、通过 ObjectToolset
  编辑 USplineComponent 触发 UpdateSpline 重算 ReparamTable、PCG Normal To Density 与
  World Ray Hit Query Ground-Tag 过滤及 Spline Sampler 无缝模块拼接。在使用 UnrealMCP
  构建或调试 UE6 PCG 图、样条或批量导入 glTF 网格时触发。
targets:
  - '*'
---
# UE6 PCG & UnrealMCP 实测踩坑速查

## 1. Slow Task 串行约束与排布技巧
- `StaticMeshToolset.ImportFile`、`TextureToolset.ImportFile`、`MaterialToolset.Recompile`、`AssetToolset.Duplicate`、`AssetToolset.SaveAsset`、`LevelToolset.SaveCurrentLevel` 以及修改贴图 `CompressionSettings` 都会触发编辑器 Slow Task。
- 同一轮并行调用多个上述工具会被拒绝（`the Unreal Editor is running a slow task`）。
- **最佳实践**：每轮最多放 **1 个** Slow Task 调用，且将其放在该轮并行工具调用的**最后一位**（避免紧随其后的非 Slow Task 调用因 100ms 重叠窗口被误拒）。其余纯读/纯内存写操作（`SetMaterial`、`MaterialInstanceToolset.Set*Parameter`、节点连线等）放在它前面可零报错整批完成。

## 2. UE6 `PCG Static Mesh Spawner` 的 `meshSelector` 与碰撞
- 旧版 `MeshSelectorType` / `MeshSelectorParameters` 在 UE6 已弃用，必须使用 `FInstancedStruct`：
```json
{
  "meshSelector": {
    "_structType": "/Script/PCG.PCGMeshSelectorSimpleStruct",
    "meshes": ["/Plugin/Path/SM_Example.SM_Example"],
    "templateDescriptor": {
      "_structType": "/Script/PCG.PCGStaticMeshDescriptorWrapper",
      "descriptor": {
        "bUseDefaultCollision": true,
        "bodyInstance": {
          "collisionEnabled": "QueryAndPhysics",
          "collisionProfileName": "BlockAll"
        }
      }
    }
  }
}
```
- **关键坑点**：`FPCGStaticMeshDescriptorWrapper` 默认 `bodyInstance.collisionEnabled` 为 `NoCollision`！PVP 战斗地图中的天桥、柱廊、掩体、护栏等必须显式配置 `QueryAndPhysics` + `BlockAll` 与 `bUseDefaultCollision: true`。

## 3. 通过 `ObjectToolset.SetProperties` 编辑 `USplineComponent` 供 PCG 采样
1. **数组扩缩两步法**：修改 `SplineCurves.Position.Points` 数量（如默认 2 点改为 N 点）时，直接写入会报错 `ArrayAdd: elements changed alongside the size change`。必须先将 `Position/Rotation/Scale.Points` 置空 `[]`，下一轮再写入完整数组（2→2 直线段可直接单步覆盖）。
2. **必须触发 `UpdateSpline()`**：仅写 `SplineCurves.Position.Points` **不会更新 `ReparamTable`**，导致样条长度停留在默认 `0..100 cm`，PCG `Spline Sampler`（`Distance` 模式）最多只能采到 1 米。写入点位后必须追加修改一次 `ReparamStepsPerSegment`（例如 `10 -> 12`，或之后 `12 -> 13`）以触发 `USplineComponent::UpdateSpline()` 重算弧长表与切线。

## 4. PCG 节点逻辑踩坑
- **`Normal To Density` 偏移陷阱**：该节点输出 `dot(N, Target) + offset`。筛选水平屋面应保持 `offset: 0.0`，再通过下游 `Density Filter`（`lowerBound: 0.95, upperBound: 1.0`）过滤平顶；切勿设 `offset: -0.92`（会把平顶压到 `0.08` 全部滤空）。
- **`Projection` 误命中树冠/小品**：沿街道或广场做 `Projection` 到 `World Ray Hit Query` 时，若不做过滤，射线从高处向下会命中树冠、亭顶等 `ECC_WorldStatic` 物体导致护栏/路灯浮空。务必给实际地面/道路/桥梁 Actor 添加统一 Tag（如 `PCG_GroundSurface`），并在 `World Ray Hit Query` 设置 `"actorTagFilter": "Include", "actorTagsList": "PCG_GroundSurface"`。
- **样条模块化无缝拼接**：用 `Spline Sampler`（`Distance` 模式）拼接连廊或栏杆标准节时，`bFitToCurve: true` 会在不能整除时拉大节距形成肉眼可见的空缝。应设 `bFitToCurve: false` 并将 `distanceIncrement` 略小于模型长度（如 600 cm 标准节用 `580 cm`）。

## 5. Blender 5.3 + glTF (`.glb`) 导入 UE6 关键注意事项
- **本机 Blender 路径**：若 `PATH` 中未找到 `blender`，检查 Steam 安装目录 `C:\Program Files (x86)\Steam\steamapps\common\Blender\blender.exe`（内置 Python 3.13 + NumPy + Cycles GPU，可直接无头批量建模、烘焙/生成贴图与渲染 QA 预览图）。
- **必须设置 `bRecomputeNormals: false`**：`StaticMeshToolset.ImportFile` 的 `bRecomputeNormals` 默认为 `true`！导入含自定义球面/径向树叶法线、Weighted Normal 倒角法线或内向法线天空球的 `.glb` 时，**务必显式传 `"bRecomputeNormals": false`**，且 Blender 导出前挂 `Triangulate(keep_custom_normals=True)` 保证切线完整导出。
- **Interchange 子目录规则**：`StaticMeshToolset.ImportFile` 会在 `folderPath` 下自动新建 `<assetName>/StaticMeshes/<assetName>`。原地覆盖已有资产 `/.../Meshes/SM_Foo/StaticMeshes/SM_Foo` 时，`folderPath` 必须传父目录 `/.../Meshes`，不要重复拼入 `/SM_Foo`。
- 按标准 glTF 2.0（米制、右手 Y-up）导出并在 `StaticMeshToolset.ImportFile` 设置 `bImportMaterials: false, bCombineMeshes: true`，UE Interchange 会自动无损换算为厘米制 Z-up 且保留全部命名材质槽，随后用 `StaticMeshToolset.SetMaterial` 绑定工程已有 `MI_*` 实例即可。
- **材质属性依赖顺序（`CanEditChange`）**：修改 `Material` 的 `OpacityMaskClipValue` 前必须先在上一轮将 `BlendMode` 设为 `BLEND_Masked`；修改 `TranslucencyLightingMode` 前必须先将 `BlendMode` 设为 `BLEND_Translucent`。同理，修改 `SkyLightComponent.LowerHemisphereColor` 前必须先在上一轮将 `bLowerHemisphereIsBlack` 设为 `true`。

## 6. Lumen 风格化晴天阴影发黑与多层城市台地碰撞踩坑
- **建筑阴影发黑根因**：在未烘焙光照的 Lumen 大城市场景中，若 `SkyLight` 处于 `Stationary` + `CastShadows: false` 且下半球纯黑，超高层建筑背阴面与下沉街谷会出现死黑。需将 `SkyLight` 与 `DirectionalLight` 改为 `Movable`，开启 `SkyLight.CastShadows: true` + `bRealTimeCapture: true` + 冷蓝 `LowerHemisphereColor`，并在 `PostProcessVolume` 中组合开启 `LumenSkylightLeaking`（约 `0.12~0.18` + 冷蓝 Tint）、`LumenDiffuseColorBoost`（`1.3~1.5`）、扩大 `LumenSceneViewDistance` / `LumenMaxTraceDistance`（大都市至少 `50000+`）、降低 ACES `FilmToe`（`0.28~0.36`）与 `LocalExposureShadowContrastScale`（`0.60~0.70`）。
- **多层跨高差建筑台地网格碰撞与道路纵坡贴合**：当用单一 Blender 组合网格同时覆盖高架广场、下沉车道护坡与下沉广场时，默认的自动凸包碰撞会把下沉通道封死导致角色与 PCG 射线全部命中在半空；导入后必须立即调用 `StaticMeshToolset.SetCollisionComplexity("CTF_UseComplexAsSimple")`。同时，下沉道路下方的防穿帮衬底与护坡底缘必须先沿整条道路多点 `TraceWorld` 采样真实纵坡并留足 ≥40cm 净空，防止路面因斜坡下沉而切穿平底衬板。
