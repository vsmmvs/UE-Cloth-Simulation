<p align="right">
  <a href="README.md">简体中文</a> | <strong>English</strong>
</p>

# UE Cloth Simulation (UCS) — v1.3.3

![UE Cloth Simulation Cover](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

**UE Cloth Simulation (UCS)** is an open-source, native C++ cloth physics plugin for **Unreal Engine 5.8 (Windows x64)** providing **Bone Cloth**, **Bone Spring**, **Full Two-Way Mutual Collision (Bone ↔ Bone, Mesh ↔ Mesh, Bone/Spring ↔ Mesh)**, **Skeletal Mesh Cloth**, and the **v1.3.1 Offline Bone Cloth & Bone Spring Animation Baker (0 ms runtime physics cost)** with zero external third-party runtime dependencies.

[Chinese User Guide (v1.3.3, includes Baking Tutorial)](Docs/UCS_User_Guide_CN.md) · [English User Guide](Docs/UCS_User_Guide_EN.md) · [Report an Issue / Support](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

---

## Changes in v1.3.3

Bone cloth now batches bounds tests and contact activation and indexes small surface pairs directly. Body collision reuses conservative bounds within one solve and checks again when endpoints leave the region. Existing thickness, substep and convergence settings apply. Rebuild both runtime and editor modules together.

## Changes in v1.3.2

- Bound bone cloth contact distances using local reference clearance and allow more room near free ends. Fix near-pin amplification, missed substep contacts and visible displacement at zero blend weight.
- Validate prebuilt mesh constraints, reseed equipment colliders after reset and synchronize substep sampling.
- Check bake inputs, retain node identifiers in the temporary Blueprint and check track and package writes. Bake to a copy and inspect the compressed pose first.

## What's New in v1.3.1: Offline Bone Cloth & Bone Spring Baking

- **0 ms Runtime Physics Cost**: Deterministically bake Bone Cloth, Bone Spring, mutual bone-chain collisions, and static body colliders straight into native `AnimSequence` assets—ideal for indie game performance optimization, crowds, cinematics, and idle/locomotion loops.
- **5 Editor Entry Points**: Main menu **Tools → UCS**, AnimBlueprint Editor toolbar button, Animation Editor toolbar button, and Content Browser right-click on `AnimBlueprint` or `AnimSequence` (single & multi-select batch).
- **3D Virtual Velocity & Extra Wind**: Inject 3-axis `VirtualVelocity (cm/s)` (Component-Local or World Space) into in-place animations, automatically accumulate `Root Motion`, and layer temporary bake-time wind without modifying your AnimBP.
- **Seamless Looping Pre-Roll & Seam Blending**: Pre-roll loop cycles before capture and smoothly converge end-to-start residuals to eliminate loop pop.
- **Zero-Weight Pause & Safe Transient Rewire**: Automatically bypasses test `SequencePlayer` nodes in transient memory when baking (never mutating your `.uasset`), and pauses physics cleanly at `0 ms` when node `BlendWeight == 0`.

---

## Key Features

| Feature | Description |
| --- | --- |
| **Bone Cloth** | AnimGraph-driven bone-chain cloth simulation for hair, ribbons, tails, capes, and bone-driven skirts, with line, sequential open/loop cross-links, proximity mesh connections, and depth-graded parameter curves. |
| **Offline Bone Cloth & Spring Baking** | Deterministic offline baker supporting Full Sequence Copy, Overwrite Source, and Physics Bones Only modes, batch baking, 3D virtual velocity, loop seam blending, and Blueprint/Python automation (`UUCSBoneBakeLibrary`). |
| **Full Two-Way Mutual Collision** | Two-way contact solving across **Bone ↔ Bone**, **Mesh ↔ Mesh**, and **Bone/Spring ↔ Mesh** while preserving each node/component's independent physics settings via one-sided setup. |
| **Bone Spring** | Secondary spring-damper bounce for soft ornaments and local bones with configurable spring power, displacement limits, normal-axis constraints, and static collider contacts. |
| **Skeletal Mesh Cloth** | Author garment cloth assets directly from Skeletal Mesh LOD0 sections/islands (or FBX source parts) using the built-in interactive **Mesh Proxy Painter** with Fixed/Move/Invalid/Motion-Limit brushes. |
| **Static Body Colliders** | Combine multiple Physics Assets containing bone-bound spheres, capsules, and tapered capsules. Includes dedicated editor tools for creating empty collider assets and synchronized left/right mirrored colliders. |
| **Physics Presets & Controls** | Reusable bone and mesh physics preset Data Assets, visibility & distance culling, zero-weight pause, stop-motion frame-rate presentation, take recording, and runtime Blueprint controls. |

---

## Showcase Previews (Official UE 5.8)

| Mutual Bone-Chain Collision (OFF vs ON) | Skirt Cross-Link & Leg Collider Comparison |
| :---: | :---: |
| ![Mutual Collision](Docs/Media/02_Compare_MutualCollision_1920x1080.png) | ![Skirt Comparison](Docs/Media/03_Compare_Skirt_CrossLink_Collider_1920x1080.png) |

| Flowing Hair Bone Cloth | Bone Spring Dynamics |
| :---: | :---: |
| ![Hair Flow](Docs/Media/01_Hero_HairFlow_1920x1080.png) | ![Bone Spring](Docs/Media/04_Showcase_BoneSpring_1920x1080.png) |

---

## Installation (Source Build)

This repository distributes **v1.3.3 pure C++ source** (no `Binaries/`), compatible with **Official Epic Launcher UE 5.8** as well as **custom source builds of UE 5.8** (such as MooaToon 5.8). Requires Visual Studio 2022 with the C++ Game Development workload.

> **Important**: Copy `UCS/` into **`<YourProject>/Plugins/UCS/`** — **do NOT place pure source directly into `Engine/Plugins/`**, as Unreal Engine refuses to auto-compile engine-directory plugins at startup (`Engine modules cannot be compiled at runtime`).

1. Clone or download this repository and copy the **`UCS/`** folder into **`<YourProject>/Plugins/UCS/`** (verify path `<YourProject>/Plugins/UCS/UCS.uplugin`).
2. If your project is Blueprint-only, add a single empty C++ class from the editor first to convert it to a C++ project, then close the editor.
3. Open your `.uproject` and click **Yes** when prompted to compile `UCSBones` and `UCSBonesEditor` (or generate VS project files and build from your IDE).
4. Open **Edit → Plugins** and ensure **UE Cloth Simulation (UCS) v1.3.3** is enabled.

For full documentation, see [Chinese User Guide (v1.3.3)](Docs/UCS_User_Guide_CN.md) or [English User Guide](Docs/UCS_User_Guide_EN.md).

---

## Technical Overview

- **Version**: `v1.3.3` (Chinese localized editor UI & baking workflow)
- **Code Modules**: `UCSBones` (Runtime), `UCSBonesEditor` (UncookedOnly / Editor)
- **Supported Engine**: Official Unreal Engine 5.8 (Windows x64) and compatible UE 5.8 source builds
- **Verified Targets**: Official UE 5.8.4 `RunUAT BuildPlugin` — Win64 Editor Development, Game Development, and Game Shipping (0 errors)
- **Third-Party Dependencies**: None (100% native Unreal Engine C++)

---

## Support

For bug reports, questions, or feature requests, please open an issue on [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues).
