# `L_Shinjuku_Tochomae` 新宿都厅前 PVP 地图 UnrealMCP PCG 建造与细化方案

## 1. 目标与视觉基准

严格对齐 [`Docs/References/ShinjukuTochomae/`](../References/ShinjukuTochomae/) 下已确认的 5 张日漫下午晴空参考图（无人物、无车辆、完整战前街景）：
- **01 宏观鸟瞰**：全地图 5 栋地标建筑 + 屋顶 HVAC/管道/护栏 PCG + 双层路网 + 远景高楼天际线
- **02 中央通向西**：下沉主战道、都厅第一本厅舍与议事堂花岗岩网格、住友玻璃中庭、行道树与绿篱、西侧新宿中央公园树冠
- **03 中央通向东**：钢结构玻璃空中连廊、石材百叶地铁排风亭、三井大厦斜交 X 幕墙、京王广场双塔、过街天桥与信号灯
- **04 都民广场**：丹下健三半圆弧通高巨柱柱廊、放射状花岗岩广场、弧形矮墙与护栏、广场亭/长椅/灯柱
- **05 议事堂通高架路口**：上层道路护栏/地铁玻璃雨棚/路灯、跨路封闭式玻璃天桥、都厅双塔仰视与晴空积云

---

## 2. 阶段实施路线

### Phase 1：日漫下午晴空灯光与体积云系统（Lighting）
- **DirectionalLight_Sun**：调整为下午 15:00 西南侧入射角（`Pitch ≈ -38°, Yaw ≈ -128°`），暖白清晰阳光与合适照度，拉出清晰建筑投影层次。
- **SkyAtmosphere**：增强清澈瑞利蓝天与高空通透度，优化远景高楼大气透视，消除死黑剪影。
- **VolumetricCloud**：新增 `VolumetricCloud` Actor，复制引擎 `m_SimpleVolumetricCloud_Inst` 至 `/ShinjukuShowdown/Environment/Tochomae/Materials/MI_VolumetricCloud_AnimeDay`，调校出典型日漫晴空立体白色积云（覆盖度适中，保留大面积清澈蓝天）。
- **SkyLight + ExponentialHeightFog + PostProcessVolume_Shinjuku**：开启 `SkyLight` 实时捕获增强冷蓝阴影反弹光；修正 `ExponentialHeightFog` 黑色散射为清澈天蓝远景薄雾；微调后处理自动曝光与清新日漫饱和度。

### Phase 2：建筑玻璃、花岗岩外立面与天际线材质细化（Materials）
- 调整 `M_Shinjuku_Glass_Opaque` / `M_Shinjuku_Glass_Trans` / `MI_B1_CanopyGlass`，将过于鲜艳的塑料钴蓝改为通透建筑灰蓝高反光玻璃。
- 调整 `MI_Skyline_Buildings`，提亮远景高楼外立面灰白/冷蓝基调，匹配日漫晴朗大气透视。
- 微调 `MI_B1..B5_Ext/Spandrel`、`MI_Shinjuku_Sidewalk`、`MI_Tree_Foliage`、`MI_Kit_*`，统一丹下健三暖浅灰花岗岩、三井深枪灰钢骨、住友暖象牙白与清新翠绿树冠色板。

### Phase 3：高细节日漫风格 PCG 模块化资产补全（Modular Meshes）
在 `/ShinjukuShowdown/Environment/Tochomae/PCG/Meshes/` 通过 Interchange 导入程序化生成的干净低模 PBR/风格化 `.glb` 模块，并赋予现有/新建 `MI_*` 材质实例：
1. `SM_PCG_ZelkovaTree_A` / `SM_PCG_ZelkovaTree_B`：多层自然分枝与错落树冠的日式榉树（替代占位球体树，同时更新 `BP_Shinjuku_StreetDressing.HISM_Trees`）。
2. `SM_PCG_RoadsideHedge_4m`：4m 宽花岗岩路缘树池 + 修剪绿篱模块。
3. `SM_PCG_TominColonnadePier`：都民广场弧形柱廊通高花岗岩巨柱（带石材分缝、柱基、柱头横梁）。
4. `SM_PCG_PlazaBalustrade_4m`：4m 都民广场花岗岩台阶矮墙 + 金属扶手模块。
5. `SM_PCG_SkybridgeBay_6m` & `SM_PCG_SkybridgePier`：6m 钢桁架玻璃封闭式空中连廊标准节与实体承重柱（替换原悬空灰块 `Kit_Skybridge_ChuoEast`）。
6. `SM_PCG_RoofChillerRow` / `SM_PCG_RoofDuct_4m`：屋顶多风扇冷机阵列与风管设备模块（配合现有 `SM_Kit_HVAC_Large/Small`）。
7. `SM_PCG_ShinjukuLamp_Bent`：新宿都厅前标志性折臂银灰路灯。
8. `SM_PCG_LouveredVent`：花岗岩包边+金属百叶地铁排风亭。

### Phase 4：构建并执行 5 套参数化 UE5 PCG Graph（`/ShinjukuShowdown/Environment/Tochomae/PCG/`）
所有 PCG Graph 均暴露可调参数（间距、缩放区间、随机种子、资产列表），并在关卡 `Shinjuku/PCG` 文件夹内以 `PCGVolume` + 带标签 `Spline` 驱动（归入 `DL_Env_Core` / `DL_Mode_PVP`）：
1. **`PCG_Tochomae_RooftopDressing`**：基于 `World Ray Hit Query` + `Surface Sampler` + `Normal To Density`（仅水平屋面）+ `Self Pruning` + `Static Mesh Spawner`，在 B1–B5 屋顶与裙房屋顶生成 HVAC 机组、风管与排风塔。
2. **`PCG_Tochomae_TominPlaza`**：基于半圆弧 Spline（`PCG_Tomin_ColonnadeArc`、`PCG_Tomin_BalustradeArc`）通过 `Get Spline Data` → `Spline Sampler` → `Projection` → `Static Mesh Spawner` 生成都民广场弧形通高柱廊、内弧石材矮墙护栏、广场灯柱与休憩长椅。
3. **`PCG_Tochomae_StreetSplineKit`**：沿中央通、都厅通、议事堂通人行道与隔离带 Spline（按标签区分 `PCG_Spline_Hedge`、`PCG_Spline_Lamp`、`PCG_Spline_Guardrail`、`PCG_Spline_Tree`）自动贴地散布绿篱、折臂路灯、人行护栏、行道树与百叶排风亭。
4. **`PCG_Tochomae_Skybridge`**：沿空中连廊 Spline（`PCG_Spline_Skybridge`）模块化生成 6m 钢构玻璃连廊标准节与两端实体支撑柱，彻底消除原悬空灰块问题。
5. **`PCG_Tochomae_ShinjukuPark`**：在西侧新宿中央公园区域及边界坡地通过 `World Ray Hit Query` + `Surface Sampler` + `Normal To Density` + `Attribute Noise` + `Transform Points` + `Self Pruning` 散布多尺度日式榉树林冠与灌木，补齐向西远景层次。

### Phase 5：5 视角实机截图验收与微调
使用 `SceneCaptureToolset.Capture` 按原 5 组精确机位重新出图，与参考图逐一对比灯光、云层、立面色板与 PCG 散布精度，最多进行 2–3 轮微调后保存全部资产与关卡（PIE 测试留给用户进行）。
