<p align="right"><a href="README.md">简体中文</a> · <strong>English</strong></p>

# UE Cloth Simulation (UCS)

![UE 5.8](https://img.shields.io/badge/Unreal_Engine-5.8-24292F?logo=unrealengine) ![Win64](https://img.shields.io/badge/Platform-Win64-1368A5) ![C++](https://img.shields.io/badge/C%2B%2B-Native-395A83) [![Personal use](https://img.shields.io/badge/Personal-Noncommercial-167C68)](LICENSE) [![Commercial license](https://img.shields.io/badge/Commercial-Fab-B95021)](https://www.fab.com/listings/743c2dc9-651c-4c1b-86f9-214925508d95)

**Simulate hair, accessories and garments in Unreal Engine.** Run secondary motion live in the Animation Blueprint or bake bone motion into a standard animation sequence for playback.

**[Get UCS on Fab](https://www.fab.com/listings/743c2dc9-651c-4c1b-86f9-214925508d95)** · [User guide](Docs/UCS_User_Guide_EN.md) · [Releases](https://github.com/vsmmvs/UE-Cloth-Simulation/releases) · [Support](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

![UCS bone cloth, springs and mesh cloth](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

> [!IMPORTANT]
> **Free for personal, non-commercial use. A valid UCS license purchased on Fab also covers commercial use of this GitHub source, including your modifications.**
> You can ship integrated projects. Standalone resale and redistribution of the plugin or source are prohibited. [Compare permissions](#licensing) · [LICENSE](LICENSE)

## Motion demos

[▶ High kick · 5 seconds](Docs/Media/01_High_Kick.mp4) · [▶ Rapid spin · 5 seconds](Docs/Media/02_Rapid_Spin.mp4)

Both sides use the same motion and 24 chains of eight joints each. Capsule collisions are off on the left and on the right. Watch the blue surface pass the orange collider at full speed and again at quarter speed.

![Capsule collision comparison during a kick and a spin](Docs/Media/High_Speed_Comparison.jpg)

<details>
<summary>View hair, spring, mutual collision and skirt comparisons</summary>

| Long hair | Single-bone spring |
| --- | --- |
| ![Hair](Docs/Media/01_Hero_HairFlow_1920x1080.png) | ![Spring](Docs/Media/04_Showcase_BoneSpring_1920x1080.png) |
| **Mutual collision** | **Skirt cross-links and leg colliders** |
| ![Mutual contacts](Docs/Media/02_Compare_MutualCollision_1920x1080.png) | ![Skirt](Docs/Media/03_Compare_Skirt_CrossLink_Collider_1920x1080.png) |

</details>

## Choose a workflow

| Goal | Starting point |
| --- | --- |
| Animate hair, ribbons or a rigged skirt | **Bone Cloth** follows chains. Use separate lines for hair or cross-link neighboring chains for skirts. [Bone setup](Docs/UCS_User_Guide_EN.md#2-bone-cloth--bone-spring-setup) |
| Add bounce to an accessory | **Bone Spring** controls how a single bone returns to its animated position and how far it can move. |
| Paint pinned regions on a garment | **Mesh Cloth** uses material sections or connected regions. Set motion limits with the proxy painter. |
| Keep a skirt off the legs or let hair push against a cape | Bind **body colliders** to bones. **Mutual collision** supports pairs of bone groups, meshes and mixed groups. |
| Reuse a take in a cinematic | **Offline baking** writes cloth and spring bone tracks to an `AnimSequence`. Disable the corresponding live solve during playback. |

The [user guide](Docs/UCS_User_Guide_EN.md) covers presets, collider mirroring, mesh painting and runtime controls. See also the [Chinese guide](Docs/UCS_User_Guide_CN.md) for batch baking.

## Build from source

This checkout targets **UCS v1.3.8 · UE 5.8 · Win64**. Install Visual Studio 2022 with the Game development with C++ workload. For a Blueprint-only project, add an empty C++ class in the editor first. Close the editor.

1. Copy the [UCS](UCS/) folder into your project's `Plugins/` directory. Check for `<Project>/Plugins/UCS/UCS.uplugin`. Putting a source-only plugin in the engine directory can prevent startup compilation.
2. Open the `.uproject` and accept the build prompt, or build your project's Editor target in your IDE. Rebuild both `UCSBones` and `UCSBonesEditor` when upgrading.
3. Enable **UE Cloth Simulation (UCS)** in **Edit → Plugins** and restart if prompted. Right-click in an Animation Blueprint's AnimGraph and search for `UCS` to find the bone dynamics node.
4. Configure one chain and play a turn to check the motion of the hair tips. For a Fab installation, follow the instructions for that version. Keep only one active installation per project.

## Licensing

| Use | Free personal license | Valid Fab purchase |
| --- | :---: | :---: |
| Personal study, research, compilation and modification | ✅ | ✅ |
| Release a personal non-commercial video or free non-commercial game | ✅ | ✅ |
| Use GitHub source for commercial games, films or ads | ❌ | ✅ |
| Commercial studio work or paid commissions | ❌ | ✅ |
| Ship your own runtime build integrated into a commercial product | ❌ | ✅ |
| Resell, rebrand for sale or publicly redistribute the plugin or source | ❌ | ❌ |

**I bought UCS on Fab. Do I need to buy the GitHub version?** No. There is no additional purchase or royalty to the UCS author. For GitHub versions released under this agreement, vsmmvs extends commercial permission to Fab license holders. Your [Fab terms](https://www.fab.com/eula) govern users, seats, collaboration and distribution.

**Can a solo developer use the free license for a paid game?** Development for sale is commercial. [Get a license on Fab](https://www.fab.com/listings/743c2dc9-651c-4c1b-86f9-214925508d95) before starting commercial use. Both Fab Personal and Professional pricing tiers allow commercial use under the applicable license.

**Can I edit the source or share my project?** You may modify UCS within your license. Remove reusable UCS code and plugins from public project files and link to the official repository. Forks permitted by GitHub and project collaboration permitted by Fab remain available.

**Is credit required?** Credits in finished work are optional. Keep copyright notices in the source. See the [LICENSE](LICENSE) or [Chinese translation](LICENSE_CN.md).

## Version and roadmap

**v1.3.8** improves stretching during fast movement, local twist on flattened surfaces and contact between short ribbons and skirts. [Previous release notes](https://github.com/vsmmvs/UE-Cloth-Simulation/blob/48b50e59754c6c3aa0c07c3e4f9799634abf56d5/README_EN.md#changes-in-v138)

Both modules were built and loaded in MooaToon 5.8.4 Win64 Editor, and animation baking was checked. Stock engine Game Development and Shipping builds have not been revalidated for this revision. UE 5.9 support is [planned](https://github.com/vsmmvs/UE-Cloth-Simulation/issues/1#issuecomment-8272605166) with no release date yet.

## Support

Include your UE and UCS versions, simulation type, steps to reproduce and an on/off comparison of the same motion in [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues). Keep private projects, purchase credentials and restricted character assets out of public reports.
