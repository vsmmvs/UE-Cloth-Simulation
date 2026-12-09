<p align="right">
  <strong>简体中文</strong> | <a href="README_EN.md">English</a>
</p>

# UE Cloth Simulation (UCS)

![UE Cloth Simulation 封面](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

**UE Cloth Simulation（简称 UCS）** 是一款面向 **Unreal Engine 5.8（Windows x64）** 的轻量级原生 C++ 实时角色布料物理插件，提供 **骨骼布料（Bone Cloth）**、**骨骼弹簧（Bone Spring）**、**骨链互碰撞（Mutual Collision）** 与 **骨骼网格布料（Skeletal Mesh Cloth）** 完整制作与求解工作流，零外部第三方运行时依赖。

本仓库为 **UCS 官方文档与技术支持主页**（插件安装包通过 **Epic Games Fab** 分发）。

[英文完整使用手册 (User Guide)](Docs/UCS_User_Guide_EN.md) · [English Homepage](README_EN.md) · [问题反馈与支持 (Issues)](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

---

## 核心功能

| 功能模块 | 说明 |
| --- | --- |
| **骨骼布料（Bone Cloth）** | 在动画蓝图 AnimGraph 中实时驱动骨链，适用于头发、马尾、飘带、披风与骨骼裙摆；支持线形、顺序非循环/循环横向约束网格及自动邻近网格连接，并支持按链深度曲线调节阻尼、恢复刚度与限角。 |
| **骨链互碰撞（Mutual Collision）** | 支持骨骼布料与布料、布料与弹簧、弹簧与弹簧（含单骨弹簧）之间的双向接触求解；各节点保留独立物理参数，仅需在一侧勾选目标节点即可生效。 |
| **骨骼弹簧（Bone Spring）** | 为饰品与局部软体骨骼添加弹性回摆，支持弹簧强度、最大偏移距离、法线轴向约束、噪波调制与静态碰撞体交互。 |
| **网格布料（Skeletal Mesh Cloth）** | 可直接从骨骼网格 LOD0 的材质分段/连通区（或原始 FBX 网格名）创建可装备布料资产，内置交互式 **Mesh Proxy Painter** 绘制固定、活动、无效及运动限制区域。 |
| **静态身体碰撞体** | 支持组合多份物理资产中的球体、胶囊体与锥形胶囊体；提供一键创建空碰撞体资产及左右骨骼对称镜像创建/联动编辑工具。 |
| **物理预设与运行时控制** | 支持可复用的骨骼/网格物理预设 Data Asset、视锥可见性与距离剔除、停格采样帧率、录制回放及完整蓝图运行时控制接口。 |

---

## 实机效果对比（官方 UE 5.8）

| 骨链互碰撞（关闭 vs 开启） | 裙面横向约束与腿部碰撞体三组对比 |
| :---: | :---: |
| ![骨链互碰撞对比](Docs/Media/02_Compare_MutualCollision_1920x1080.png) | ![裙面横向约束与腿部穿模对比](Docs/Media/03_Compare_Skirt_CrossLink_Collider_1920x1080.png) |

| 头发骨链飘动 | 骨骼弹簧动态 |
| :---: | :---: |
| ![头发骨链飘动](Docs/Media/01_Hero_HairFlow_1920x1080.png) | ![骨骼弹簧动态](Docs/Media/04_Showcase_BoneSpring_1920x1080.png) |

---

## 安装与快速上手

1. 通过 **Fab / Epic Games Launcher** 将 **UE Cloth Simulation (UCS)** 安装到 **Unreal Engine 5.8（Windows x64）** 引擎或目标工程中。
2. 打开工程后，进入 **Edit → Plugins**，确认启用 **UE Cloth Simulation (UCS)** 并按提示重启编辑器。
3. 在动画蓝图 **AnimGraph** 中搜索 **UCS Bone Cloth** / **UCS Bone Dynamics** 即可配置骨链布料或弹簧；在 Actor 蓝图中添加 **UCS Mesh Cloth Component** 即可装备网格布料。

完整安装、参数说明、碰撞体编辑与排查指南请参阅 [英文用户手册 (User Guide)](Docs/UCS_User_Guide_EN.md)。

---

## 模块与平台规格

- **包含模块**：`UCSBones`（Runtime 运行时求解模块）、`UCSBonesEditor`（Editor / UncookedOnly 编辑工具与 AnimGraph 节点模块）
- **支持引擎**：官方 Unreal Engine 5.8（Windows x64）
- **支持构建**：Win64 Editor Development / Game Development / Game Shipping（已通过 `-StrictIncludes` 严格编译验证）
- **第三方依赖**：无（100% 纯原生 Unreal Engine C++）

---

## 支持与反馈

如遇到 Bug、使用疑问或有功能建议，欢迎前往 [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues) 提交反馈。
