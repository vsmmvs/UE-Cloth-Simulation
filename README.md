<p align="right">
  <strong>简体中文</strong> | <a href="README_EN.md">English</a>
</p>

# UE Cloth Simulation (UCS) — v1.3.8

![UE Cloth Simulation 封面](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

**UE Cloth Simulation（简称 UCS）** 是一款面向 **Unreal Engine 5.8（Windows x64）** 的开源原生 C++ 角色布料物理插件，在一套工作流中完整提供 **骨骼布料（Bone Cloth）**、**骨骼弹簧（Bone Spring）**、**全场景双向互碰撞（骨骼 ↔ 骨骼、网格 ↔ 网格、骨骼／弹簧 ↔ 网格）**、**骨骼网格布料（Skeletal Mesh Cloth）** 以及 **v1.3.1 新增的骨骼布料 / 骨骼弹簧离线动画烘焙系统（运行时 0 ms 物理开销）**，零外部第三方运行时依赖。

[中文完整使用手册（含 v1.3.8 烘焙教程）](Docs/UCS_User_Guide_CN.md) · [English User Guide](Docs/UCS_User_Guide_EN.md) · [English Homepage](README_EN.md) · [问题反馈与支持 (Issues)](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

---

## v1.3.8 修订

- 改善高速抬腿时固定端附近的碰撞响应，减少相邻骨段的极端拉伸与压缩。
- 自动生成的布面三角形被压扁时，抑制局部骨骼的异常扭转。修正仅作用于输出朝向，保留粒子位置和摆动方向。
- 线链与布面配对时，同时考虑双方的碰撞厚度。靠近固定端的目标间距随可用链长逐渐增大，减轻短缎带对裙面的挤压。

升级时请一起重新编译 UCSBones 和 UCSBonesEditor。

### 高速碰撞演示

[高速抬腿 · 5 秒](Docs/Media/01_High_Kick.mp4) · [快速旋转 · 5 秒](Docs/Media/02_Rapid_Spin.mp4)

两段演示使用 24 条骨链，每条 8 个关节。左右两侧输入相同，左侧关闭胶囊碰撞，右侧开启。蓝色为骨链驱动的示意布面，橙色为碰撞体。每段包含原速播放和四分之一速回放。

![抬腿和转身时的碰撞开关对比](Docs/Media/High_Speed_Comparison.jpg)

## v1.3.4 修订

修复已打开的动画蓝图重新编译后，预览实例丢失互碰撞配对的问题。仅在编辑器预览实例初始化时，从新生成类的默认对象恢复配对数据。保留节点参数和接线。

骨骼布料的无面线链与三角布面直接配对时，新增线段内部接触检测，并按参考姿势判断分离方向。双布面仍使用原求解路径。升级时请一起重新编译运行时和编辑器模块。

编译动画蓝图，在动画蓝图预览模式下选中节点即可查看直接配对，包含对方指定的关系。A → B 和 B → C 不会自动生成 A ↔ C。需要这组碰撞时，在 A 或 C 的目标列表中补上另一方即可。列表显示已编译的关系，黄色球表示粒子半径。

## v1.3.3 修订

优化多层骨骼布料互碰撞的包围盒筛选、候选索引和接触激活。在同一次求解内复用身体碰撞粗筛结果，端点离开缓存区域后重新检查。沿用现有厚度、子步和收敛设置。升级时请重新编译运行时与编辑器两个模块。

## v1.3.2 修订

- 骨骼布料按参考姿势的局部间距限制互碰厚度，给自由末端预留空间。修正近固定点放大、同帧子步漏检和零权重时的显示偏移。
- 加强网格服装的预构建校验、重置后碰撞历史初始化和多子步采样。
- 烘焙前检查输入连接，保留临时蓝图的节点标识，校验写轨和保存结果。建议先输出独立副本，核对压缩后姿态。

## v1.3.1 新增亮点：骨骼布料 / 骨骼弹簧离线烘焙

- **运行时 0 ms 物理开销**：将骨骼布料、骨骼弹簧、骨骼互碰撞及静态身体碰撞体离线结算并写入原生 `AnimSequence`，游戏运行时直接播放普通骨骼动画，适合独立游戏性能优化、多角色同屏、过场动画与待机／跑动循环。
- **5 种快捷入口**：顶部菜单 **工具 → UCS 物理工具**、动画蓝图编辑器工具栏 **UCS 烘焙**、动画序列编辑器工具栏 **UCS 烘焙**、内容浏览器右键 `AnimBlueprint` / `AnimSequence`（支持批量多选）。
- **原地动画 3D 虚拟速度与风场**：支持三轴 `虚拟移动速度 XYZ (cm/s)`（局部／世界空间）、自动叠加 `Root Motion` 位移与烘焙期附加风力（不修改原动画蓝图）。
- **无缝循环预热与首尾缝合**：循环动画自动空跑预热圈数并用平滑曲线收敛首尾误差，消除循环接缝跳变。
- **零侵入式智能兼容**：自动在内存中临时绕过物理蓝图入口残留的测试 `SequencePlayer`（不修改原 `.uasset`），配合骨骼节点新增的 **零权重时暂停解算**，可在烘焙动画与实时物理间无缝零开销切换。

---

## 核心功能

| 功能模块 | 说明 |
| --- | --- |
| **骨骼布料（Bone Cloth）** | 在动画蓝图 AnimGraph 中实时驱动骨链，适用于头发、马尾、飘带、披风与骨骼裙摆；支持线形、顺序非循环/循环横向约束网格及自动邻近网格连接，并支持按链深度曲线调节阻尼、恢复刚度与限角。 |
| **骨骼布料 / 弹簧离线烘焙** | 内置确定性离线烘焙器，支持完整动画副本、直接覆写原轨、仅物理骨骼轨道三种输出模式，支持批量烘焙、3D 虚拟移动速度、循环首尾无缝缝合与蓝图／Python 自动化接口（`UUCSBoneBakeLibrary`）。 |
| **全场景双向互碰撞** | 支持 **骨骼 ↔ 骨骼**、**网格 ↔ 网格** 以及 **骨骼／弹簧 ↔ 网格** 双向防穿插求解；各节点／组件保留独立物理参数，单侧配置即可双向生效。 |
| **骨骼弹簧（Bone Spring）** | 为饰品与局部软体骨骼添加弹性回摆，支持弹簧强度、最大偏移距离、法线轴向约束、噪波调制与静态碰撞体交互。 |
| **网格布料（Skeletal Mesh Cloth）** | 可直接从骨骼网格 LOD0 的材质分段/连通区（或原始 FBX 网格名）创建可装备布料资产，内置交互式 **Mesh Proxy Painter** 绘制固定、活动、无效及运动限制区域。 |
| **静态身体碰撞体** | 支持组合多份物理资产中的球体、胶囊体与锥形胶囊体；提供一键创建空碰撞体资产及左右骨骼对称镜像创建/联动编辑工具。 |
| **物理预设与运行时控制** | 支持可复用的骨骼/网格物理预设 Data Asset、视锥可见性与距离剔除、零权重自动暂停解算、停格采样帧率、录制回放及完整蓝图运行时控制接口。 |

---

## 实机效果对比（官方 UE 5.8）

| 骨链互碰撞（关闭 vs 开启） | 裙面横向约束与腿部碰撞体三组对比 |
| :---: | :---: |
| ![骨链互碰撞对比](Docs/Media/02_Compare_MutualCollision_1920x1080.png) | ![裙面横向约束与腿部穿模对比](Docs/Media/03_Compare_Skirt_CrossLink_Collider_1920x1080.png) |

| 头发骨链飘动 | 骨骼弹簧动态 |
| :---: | :---: |
| ![头发骨链飘动](Docs/Media/01_Hero_HairFlow_1920x1080.png) | ![骨骼弹簧动态](Docs/Media/04_Showcase_BoneSpring_1920x1080.png) |

---

## 安装与编译指南（源码版）

本仓库直接提供 **v1.3.8 纯源码**（不含 `Binaries/`），兼容 **Epic 官方启动器版 UE 5.8** 以及 **任意自编译源码版 UE 5.8 / MooaToon 5.8**（需安装 Visual Studio 2022 及 C++ 游戏开发工作负载）。

> **重要提醒**：请**务必将 `UCS` 放到工程目录 `<你的工程>/Plugins/UCS/`**，**切勿直接把纯源码放进引擎目录 `Engine/Plugins/`**（UE 启动时不会自动编译引擎目录插件，会报 `Engine modules cannot be compiled at runtime`）。

1. 克隆或下载本仓库，将仓库内的 **`UCS/`** 文件夹复制到 **`<你的工程>/Plugins/UCS/`**（确保路径为 `Plugins/UCS/UCS.uplugin`，不要多套一层目录）。
2. 如果是纯蓝图工程，请先在编辑器中新建任意一个空 C++ 类转为 C++ 工程，然后关闭编辑器。
3. 双击 `.uproject` 打开工程，在弹窗提示重新编译 `UCSBones` / `UCSBonesEditor` 模块时点击 **是（Yes）** 即可自动编译（或右键 `.uproject` → `Generate Visual Studio project files` 后在 IDE 中编译）。
4. 打开 **编辑 → 插件（Edit → Plugins）**，确认 **UE Cloth Simulation (UCS) v1.3.8** 已勾选启用。
5. 快速验证：
   - 在动画蓝图 **AnimGraph** 中右键搜索 **UCS 骨骼动力学**；
   - 在顶部 **工具（Tools）→ UCS 物理工具** 中可打开 **UCS：骨骼布料 / 骨骼弹簧烘焙...**；
   - 在角色蓝图 **添加组件** 中搜索 **UCS 网格布料组件**。

完整安装、参数说明、离线烘焙教程、碰撞体编辑与常见问题排查请参阅 [中文使用手册 (UCS_User_Guide_CN.md)](Docs/UCS_User_Guide_CN.md)。

---

## 仓库目录结构

```text
UE-Cloth-Simulation/
├── UCS/                        # 插件源码根目录（复制到 <你的工程>/Plugins/UCS/）
│   ├── UCS.uplugin             # 插件清单（v1.3.8，Win64）
│   ├── Source/
│   │   ├── UCSBones/           # Runtime 模块（骨骼布料/弹簧/网格布料/互碰撞核心求解）
│   │   └── UCSBonesEditor/     # UncookedOnly 模块（AnimGraph 节点、代理画笔、碰撞体工具、离线烘焙器）
│   ├── Resources/              # 插件图标资源
│   └── Config/                 # FilterPlugin.ini
├── Docs/                       # 中文完整手册、英文手册与展示图（唯一文档源）
├── README.md                   # 简体中文主页
└── README_EN.md                # English Homepage
```

---

## 模块与平台规格

- **当前版本**：`v1.3.8`（界面与烘焙工具为中文汉化版）
- **包含模块**：`UCSBones`（Runtime 运行时求解模块）、`UCSBonesEditor`（UncookedOnly 编辑工具、AnimGraph 节点与离线烘焙模块）
- **支持引擎**：官方 Unreal Engine 5.8（Windows x64）及兼容的 UE 5.8 源码版引擎（如 MooaToon 5.8）
- **1.3.8 验证范围**  在 MooaToon 5.8.4 Win64 Editor 中编译、加载两个模块并验证动画烘焙。此版本尚未重新验证官方 UE 的 Game Development 和 Shipping 构建。
- **第三方依赖**：无（100% 纯原生 Unreal Engine C++）

---

## 支持与反馈

如遇到 Bug、使用疑问或有功能建议，欢迎前往 [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues) 提交反馈。
