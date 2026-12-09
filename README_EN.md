<p align="right">
  <a href="README.md">简体中文</a> | <strong>English</strong>
</p>

# UE Cloth Simulation (UCS)

![UE Cloth Simulation Cover](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

**UE Cloth Simulation (UCS)** is a lightweight, native C++ real-time cloth physics plugin for **Unreal Engine 5.8 (Windows x64)** providing **Bone Cloth**, **Bone Spring**, **Mutual Bone-Chain Collision**, and **Skeletal Mesh Cloth** authoring and simulation with zero external third-party runtime dependencies.

This repository hosts the **official documentation, showcase previews, and issue tracker** for UCS (distributed via **Epic Games Fab**).

[User Guide (English)](Docs/UCS_User_Guide_EN.md) · [Report an Issue / Support](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

---

## Key Features

| Feature | Description |
| --- | --- |
| **Bone Cloth** | AnimGraph-driven bone-chain cloth simulation for hair, ribbons, tails, capes, and bone-driven skirts, with line, sequential open/loop cross-links, proximity mesh connections, and depth-graded parameter curves. |
| **Mutual Collision** | Two-way contact solving between Bone Cloth ↔ Bone Cloth, Bone Cloth ↔ Bone Spring, and Bone Spring ↔ Bone Spring (including single-bone springs) while keeping each node's independent physics settings. |
| **Bone Spring** | Secondary spring-damper bounce for soft ornaments and local bones with configurable spring power, displacement limits, normal-axis constraints, and static collider contacts. |
| **Skeletal Mesh Cloth** | Author garment cloth assets directly from Skeletal Mesh LOD0 sections/islands (or FBX source parts) using the built-in interactive **Mesh Proxy Painter** with Fixed/Move/Invalid/Motion-Limit brushes. |
| **Static Body Colliders** | Combine multiple Physics Assets containing bone-bound spheres, capsules, and tapered capsules. Includes dedicated editor tools for creating empty collider assets and synchronized left/right mirrored colliders. |
| **Physics Presets & Controls** | Reusable bone and mesh physics preset Data Assets, visibility & distance culling, stop-motion frame-rate presentation, take recording, and runtime Blueprint controls. |

---

## Showcase Previews (Official UE 5.8)

| Mutual Bone-Chain Collision (OFF vs ON) | Skirt Cross-Link & Leg Collider Comparison |
| :---: | :---: |
| ![Mutual Collision](Docs/Media/02_Compare_MutualCollision_1920x1080.png) | ![Skirt Comparison](Docs/Media/03_Compare_Skirt_CrossLink_Collider_1920x1080.png) |

| Flowing Hair Bone Cloth | Bone Spring Dynamics |
| :---: | :---: |
| ![Hair Flow](Docs/Media/01_Hero_HairFlow_1920x1080.png) | ![Bone Spring](Docs/Media/04_Showcase_BoneSpring_1920x1080.png) |

---

## Quick Start

1. Install **UE Cloth Simulation (UCS)** from **Fab / Epic Games Launcher** into **Unreal Engine 5.8 (Windows x64)**.
2. Open your project, go to **Edit → Plugins**, enable **UE Cloth Simulation (UCS)**, and restart the editor if prompted.
3. Search for **UCS Bone Cloth** / **UCS Bone Dynamics** in your Animation Blueprint **AnimGraph**, or add **UCS Mesh Cloth Component** to any Actor Blueprint.

For complete setup instructions, parameter tuning, collider authoring, and troubleshooting, see the [English User Guide](Docs/UCS_User_Guide_EN.md).

---

## Technical Overview

- **Code Modules**: `UCSBones` (Runtime), `UCSBonesEditor` (UncookedOnly / Editor)
- **Supported Engine**: Official Unreal Engine 5.8 (Windows x64)
- **Verified Targets**: Win64 Editor Development, Game Development, and Game Shipping (`-StrictIncludes`)
- **Third-Party Dependencies**: None (100% native Unreal Engine C++)

---

## Support

For bug reports, questions, or feature requests, please open an issue on [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues).
