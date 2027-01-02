# 风格化人物脸模（五条悟特写）Blender + UE 全链路建模与渲染计划

## 1. 参考图与风格化行业方法论调研总结

结合 YouTube / 业界成熟 3D 二次元角色制作流程（2amgoodnight Anime Face 拓扑教学、Nhij Quang 五条悟建模拆解、Arc System Works《罪恶装备》法线转移与反转外壳描边、HoYoverse 面部 SDF 阴影贴图方案）：

1. **头部与面部拓扑**：
   - 采用干净的二次元男性比例（窄而锐利的 V 型下颌与下巴、简洁平顺的颧骨平面、锋利的鼻梁棱面、内凹二次元眼窝与独立弧面眼球）。
   - 表情直接雕刻出参考图标志性的微斜上扬自信微笑（略微张开的嘴缝 + 下唇弧形阴影）。
2. **自定义法线（Custom Normals / Data Transfer）**：
   - 使用简化椭球/胶囊代理网格通过 `Data Transfer` 传递平滑面部法线，消除真实 3D 人脸在鼻侧、颧骨处的杂乱三角阴影，获得干净利落的 2D 动漫赛璐璐明暗交界线。
3. **多层曲线发片（Tapered Bezier Curve Hair）**：
   - 使用扁菱形截面的 Bezier 曲线 + 尖端收细半径生成分层的银白刺猬/飘逸发束（头皮底层 + 后脑蓬松层 + 两侧飞扬刺发层 + 不对称额前刘海），并施加外向法线柔化。
4. **六眼分层结构**：
   - 眼白弧面 + 独立高亮青蓝渐变虹膜层 + 深蓝外环 + 黑色瞳孔 + 锐利高光点，配合独立 3D 浓密上睫毛/眼睑折痕线与淡银色细眉。
5. **双引擎 NPR 渲染与描边**：
   - **轮廓线**：`Solidify` 反转法线外壳（Inverted Hull）+ 顶点组控制粗细（发梢收细、右侧逆光处减淡），Blender 与 UE 共用。
   - **内部线条与阴影**：手绘/程序化 2K 面部 BaseColor + 线条细节贴图 + **面部 SDF 阴影图（Face Shadow Map）** + 右侧暖阳高光遮罩，以及头发顺发丝方向的漫画排线贴图。
   - **光影氛围**：右上暖金色逆侧主光，在左脸颊投出经典动漫鼻影与左眼下伦勃朗高光三角，右侧发丝与脸颊边缘带柔和暖阳辉光（Bloom），背景为浅灰白柔光。

## 2. 输出目录与资产清单

- **Blender 工程与脚本**：`E:/UnrealEngine/Projecties/YanGame/Agents/Gameplay/Exports/GojoStylizedFace/`
  - `GojoStylizedFace.blend`
  - `SM_GojoStylizedFace.fbx`
  - `Textures/`: `T_Gojo_Face_BC.png`, `T_Gojo_Face_Shadow.png`, `T_Gojo_Face_SDF.png`, `T_Gojo_Face_Rim.png`, `T_Gojo_Eye_BC.png`, `T_Gojo_Hair_BC.png`
  - `Renders/`: Blender 英雄视角对比图、多角度三视图、线框与随机色 QA 图
- **Unreal Engine 资产**：`/Game/Characters/GojoStylizedFace/`
  - `SM_GojoStylizedFace`（保留自定义法线与多材质槽）
  - 对应 `T_Gojo_*` 贴图资产
  - 风格化材质：`M_Gojo_AnimeFace`, `M_Gojo_AnimeHair`, `M_Gojo_AnimeEyes`, `M_Gojo_AnimeShirt`, `M_Gojo_Outline`
  - 展示关卡：`L_GojoStylizedFace_Showcase`（含匹配镜头机位、暖阳方向光、Anime 后处理与柔光背景）

## 3. 验证与迭代闭环

1. 提取参考图精确归一化坐标网格，用 85mm 人像焦段相机精准对齐面部轮廓、五官与发束剪影。
2. Blender 建模后执行 `qa_check.py` 与多角度审阅渲染，与原图逐像素比对并多轮打磨五官、刘海、阴影形状和光感。
3. 导出 FBX + 贴图至 UE，通过 Live Unreal MCP 构建材质和展示场景，用 `SceneCaptureToolset` 实机截屏验证渲染效果与原图一致。
