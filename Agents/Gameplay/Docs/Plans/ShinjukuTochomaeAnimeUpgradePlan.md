# Shinjuku Tochomae 日漫高还原度材质 + Blender 建模升级方案

## 目标
针对 [shinjuku_tochomae_pcg_references.md](file:///C:/Users/yanlao/.gemini/antigravity/brain/45e283c7-7256-44e4-9e83-662e0463ea40/shinjuku_tochomae_pcg_references.md) 的 5 张目标参考图，彻底消除当前 UE6 场景与参考图的五大视觉差距：

1. **建筑玻璃幕墙与外墙材质**：替换平涂高饱和蓝塑料与无纹理纸板墙，新建自定义 UE6 主材质 `M_Anime_CurtainWall`、`M_Anime_CanopyGlass`、`M_Anime_Skyline`、`M_Anime_ArchSurface` + 2K 建筑窗格/室内深度/冷蓝天空菲涅尔反射/远景空气透视雾效贴图，彻底解决背景摩天楼（`SM_Shinjuku_Skyline_Ring`）发黑问题。
2. **日漫树木与灌木植被**：使用本机 **Blender 5.3.1**（RTX 4070 Ti SUPER）构建有机分枝榉树 + 多层透光 Alpha 叶片卡片网格（附带球面/径向自定义法线传递），配合 UE6 `TwoSidedFoliage + Masked` 次表面散射主材质 `M_Anime_Foliage_TwoSided`，彻底替换当前的低模棱面块。
3. **道路沥青、人行道与都民广场放射铺装**：重构明亮日漫冷灰沥青、干净日式花岗岩人行道砖、以及用 Blender 建模的都民广场同心放射石材地面 `SM_TominPlaza_RadialFloor`。
4. **核心建筑小品与街具 Blender 精模**：用 Blender 5.3.1 统一制作带倒角、加权法线与 QA 质检的过街玻璃桁架天桥、修长拉丝银路灯、纤细不锈钢人行护栏、日式横置交通信号灯龙门、百叶地铁通风塔、都民广场岗亭、玻璃地铁口雨棚与屋顶精密冷却机组。
5. **日漫积云天空与清透冷蓝阴影光照**：用 4K 高锐度日漫雕塑感积云天空穹顶（`SM_Anime_CloudDome` + `M_Anime_CloudDome`）叠加物理 `SkyAtmosphere` 钴蓝天空，替代模糊体积云；抬升冷蓝天光补光与后期阴影色调，消除发黑死暗区域。
6. **穿插与构图修复**：修正都民广场亭顶长树、`Kit_Tomin_Light_1/2` 路中灰柱、以及都民广场柱廊与议会栋屋檐高度对齐问题。

## 阶段划分
1. **贴图套件生成（2K/4K）**：日漫榉树叶簇 RGBA+法线、榉树树皮、写字楼玻璃幕墙（含室内深度/窗框/Roughness-Metallic-Mask）、远景明亮高层立面、建筑花岗岩预制板、日漫沥青、人行道铺装、都民广场同心放射石材、4K 日漫积云天空。
2. **UE6 自定义主材质与实例管线**：在 `/ShinjukuShowdown/Environment/Tochomae/Materials/Anime/` 创建 6 套 Master Material 并批量绑定至 6 座地标建筑、天际线环、道路桥梁与广场。
3. **Blender 5.3.1 建模与 QA**：生成 12 个核心 `.glb` 模型并运行 `blender-asset-qa` 几何校验与多角度预览渲染。
4. **导入、PCG 重算与穿插清理**：串行导入 UE6，绑定材质，替换 `BP_Shinjuku_StreetDressing` HISM 与 PCG 节点资产，修正都民广场穿插并重算全部 11 个 `PCGVolume`。
5. **光照与后期氛围精调**：校准太阳高度角、SkyAtmosphere、SkyLight、PostProcessVolume 与 ReflectionCapture。
6. **五视角实机对比验收与迭代**：逐图对比 5 张参考图，修补细节并保存全部新资产与关卡。
