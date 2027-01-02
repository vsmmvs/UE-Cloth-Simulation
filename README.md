<p align="right"><strong>简体中文</strong> · <a href="README_EN.md">English</a></p>

# UE Cloth Simulation (UCS)

![UE 5.8](https://img.shields.io/badge/Unreal_Engine-5.8-24292F?logo=unrealengine) ![Win64](https://img.shields.io/badge/Platform-Win64-1368A5) ![C++](https://img.shields.io/badge/C%2B%2B-Native-395A83) [![Personal use](https://img.shields.io/badge/Personal-Noncommercial-167C68)](LICENSE_CN.md) [![Commercial license](https://img.shields.io/badge/Commercial-Fab-B95021)](https://www.fab.com/listings/743c2dc9-651c-4c1b-86f9-214925508d95)

**让头发随转身甩动，让裙摆避开抬起的腿。** UCS 在 Unreal Engine 里实时模拟角色的骨链与服装，也可以把骨骼运动烘焙成普通动画序列。

**[获取 Fab 商业许可](https://www.fab.com/listings/743c2dc9-651c-4c1b-86f9-214925508d95)**　·　[使用手册](Docs/UCS_User_Guide_CN.md)　·　[下载与发行记录](https://github.com/vsmmvs/UE-Cloth-Simulation/releases)　·　[问题反馈](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

![UCS 骨骼布料、弹簧与网格布料展示](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

> [!IMPORTANT]
> **个人非商业用途免费。已在 Fab 购买有效 UCS 许可的用户，可以直接修改并商用 GitHub 源码。**
> 可随项目发布集成了 UCS 的成品。禁止独立转售或再分发插件及源码。[许可对照](#许可与商业使用) · [中文译文](LICENSE_CN.md) · [LICENSE](LICENSE)

## 动作演示

[▶ 高速抬腿 · 5 秒](Docs/Media/01_High_Kick.mp4)　·　[▶ 快速旋转 · 5 秒](Docs/Media/02_Rapid_Spin.mp4)

两侧使用同一段动作和 24 条骨链，每条 8 个关节。左侧关闭胶囊碰撞，右侧开启。先看原速，再看四分之一速回放，观察蓝色布面经过橙色胶囊时的变化。

![高速抬腿与转身的胶囊碰撞开关对照](Docs/Media/High_Speed_Comparison.jpg)

<details>
<summary>展开查看头发、弹簧、骨链互碰与裙摆横向连接</summary>

| 长发随动 | 单骨弹簧 |
| --- | --- |
| ![长发骨链](Docs/Media/01_Hero_HairFlow_1920x1080.png) | ![弹簧回摆](Docs/Media/04_Showcase_BoneSpring_1920x1080.png) |
| **互碰撞开关** | **裙摆横向连接与腿部碰撞** |
| ![互碰撞](Docs/Media/02_Compare_MutualCollision_1920x1080.png) | ![裙摆](Docs/Media/03_Compare_Skirt_CrossLink_Collider_1920x1080.png) |

</details>

## 选哪种模拟方式

| 你想做的效果 | 从这里开始 |
| --- | --- |
| 发束、飘带或有骨链的裙摆 | **骨骼布料**沿骨链模拟。独立发束用线，裙摆可把相邻链横向连接。[骨链设置](Docs/UCS_User_Guide_CN.md#2-骨骼布料与骨骼弹簧配置) |
| 发饰或挂件随动作回弹 | **骨骼弹簧**控制单骨的跟随、回弹和偏移范围。 |
| 直接在衣服网格上画出固定区 | **网格布料**按材质分段或连通区域创建，在代理画笔中指定可动范围。 |
| 裙摆避腿、发束与披风相互推开 | **身体碰撞体**跟随骨骼。**双向互碰**支持骨链、网格和混合配对。 |
| 在过场动画中复用同一段物理运动 | **离线烘焙**将骨骼布料和弹簧写入 `AnimSequence`，回放时可停用对应的实时求解。 |

[中文使用手册](Docs/UCS_User_Guide_CN.md)包含预设、对称碰撞体、网格绘制、运行时控制和批量烘焙。[English guide](Docs/UCS_User_Guide_EN.md)

## 从源码安装

本仓库提供 **v1.3.8 · UE 5.8 · Win64** 源码。准备 Visual Studio 2022，安装“使用 C++ 的游戏开发”工作负载。纯蓝图工程先在编辑器中添加一个空 C++ 类，再关闭编辑器。

1. 下载仓库，将 [UCS](UCS/) 文件夹复制到工程的 `Plugins/` 下。检查最终路径为 `<工程>/Plugins/UCS/UCS.uplugin`。纯源码版应装在工程目录，放入引擎插件目录可能无法在启动时编译。
2. 打开 `.uproject` 并确认编译，或在 IDE 中构建工程的 Editor 目标。升级时一起重编 `UCSBones` 和 `UCSBonesEditor`。
3. 在 **编辑 → 插件** 中启用 **UE Cloth Simulation (UCS)**，按提示重启。打开动画蓝图的 AnimGraph，右键搜索 `UCS`，应能找到骨骼动力学节点。
4. 配置一条骨链，播放转身动作检查发尾是否随动。如果安装的是 Fab 版本，请使用对应版本的安装流程，避免项目与引擎同时加载两份 UCS。

## 许可与商业使用

| 使用场景 | GitHub 个人免费许可 | 已购有效 Fab 许可 |
| --- | :---: | :---: |
| 个人学习、研究、编译和修改源码 | ✅ | ✅ |
| 发布个人非商业视频或免费非商业游戏成品 | ✅ | ✅ |
| 使用 GitHub 源码开发付费游戏、商业动画或广告 | ❌ | ✅ |
| 企业商业制作、付费委托 | ❌ | ✅ |
| 随商业成品发布自行编译的 UCS 运行时代码 | ❌ | ✅ |
| 独立转售、换名上架、公开再分发插件或源码 | ❌ | ❌ |

**已买过 Fab 版，还需要购买 GitHub 版吗？** 无需重复购买，也无需向 UCS 作者额外支付销售分成。vsmmvs 授权有效 Fab 许可持有人商用按本协议发布的 GitHub 源码。授权人数、席位、团队共享及分发遵循适用的 [Fab 许可](https://www.fab.com/eula)。

**个人开发的收费游戏可以免费使用吗？** 计划销售的游戏属于商业开发。请在商业使用前[通过 Fab 获取许可](https://www.fab.com/listings/743c2dc9-651c-4c1b-86f9-214925508d95)。Fab 的 Personal 与 Professional 是价格档位，均可按许可商用。

**可以修改源码或公开项目吗？** 可在授权范围内自行修改。公开工程时请移除可复用的 UCS 插件和源码，改为链接官方仓库。GitHub 条款允许的 Fork 及 Fab 许可允许的项目协作不受影响。

**需要署名吗？** 成品署名自愿，请保留源码中的版权声明。详情见 [LICENSE](LICENSE) 和[中文译文](LICENSE_CN.md)。

## 版本与计划

**v1.3.8** 改善高速动作时的骨段拉伸、布面局部扭转和短飘带对裙面的挤压。[历史更新记录](https://github.com/vsmmvs/UE-Cloth-Simulation/blob/48b50e59754c6c3aa0c07c3e4f9799634abf56d5/README.md#v138-修订)

已在 MooaToon 5.8.4 Win64 Editor 编译并加载两个模块、检查动画烘焙。本版尚未重新验证官方引擎的 Game Development 与 Shipping 构建。UE 5.9 支持[在计划中](https://github.com/vsmmvs/UE-Cloth-Simulation/issues/1#issuecomment-8272605166)，暂无发布日期。

## 反馈问题

请在 [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues) 附上 UE 与 UCS 版本、模拟方式、复现步骤和同一动作的开关对照。请勿上传私有工程、授权凭据或未获公开许可的角色资产。
