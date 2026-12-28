<p align="right">
  <a href="README.md">简体中文</a> | <strong>English</strong>
</p>

# UE Cloth Simulation (UCS) — v1.3.8

![UE Cloth Simulation Cover](Docs/Media/00_Fab_ListingCover_UCS_1920x1080.png)

**UE Cloth Simulation (UCS)** is an open-source, native C++ cloth physics plugin for **Unreal Engine 5.8 (Windows x64)** providing **Bone Cloth**, **Bone Spring**, **Full Two-Way Mutual Collision (Bone ↔ Bone, Mesh ↔ Mesh, Bone/Spring ↔ Mesh)**, **Skeletal Mesh Cloth**, and the **v1.3.1 Offline Bone Cloth & Bone Spring Animation Baker (0 ms runtime physics cost)** with zero external third-party runtime dependencies.

[Chinese User Guide (v1.3.8, includes Baking Tutorial)](Docs/UCS_User_Guide_CN.md) · [English User Guide](Docs/UCS_User_Guide_EN.md) · [Report an Issue / Support](https://github.com/vsmmvs/UE-Cloth-Simulation/issues)

---

## Changes in v1.3.8

- Improve contact response near pinned roots during fast leg raises and reduce extreme compression and stretching in adjacent bone segments.
- Suppress abrupt local twist when automatically generated triangles flatten. The correction acts on output orientation and preserves simulated positions and swing direction.
- Account for both thickness profiles when pairing a chain with a sheet. Increase the target gap gradually with distance from the anchor to reduce pressure from short ribbons.

Rebuild both UCSBones and UCSBonesEditor when upgrading.

### High-speed collision demos

[Leg raise · 5 seconds](Docs/Media/01_High_Kick.mp4) · [Rapid spin · 5 seconds](Docs/Media/02_Rapid_Spin.mp4)

Both panels use the same motion and 24 chains of 8 joints each. Capsule collision is disabled on the left and enabled on the right. Blue shows the bone-driven surface and orange shows the collider. Each clip includes a real-time pass and a quarter-speed replay.

![Collision comparison during a leg raise and a spin](Docs/Media/High_Speed_Comparison.jpg)

## Changes in v1.3.4

Fixes a preview-only failure after recompiling an open Animation Blueprint. During EditorPreview initialization, UCS restores the generated pairing data from the new class defaults. The runtime path and authored node settings are unchanged.

For bone cloth, direct pairs between a chain without faces and a triangulated surface now test segment interiors and use the reference pose to select the contact side. Existing surface pairs keep their previous solver. Rebuild both modules together.

Compile the Animation Blueprint and select a node in its preview to see direct partners, including incoming references. A → B and B → C do not create A ↔ C. Add A or C to the other node’s list for that contact. The list shows compiled pairs. Yellow spheres show particle radii.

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

This repository distributes **v1.3.8 pure C++ source** (no `Binaries/`), compatible with **Official Epic Launcher UE 5.8** as well as **custom source builds of UE 5.8** (such as MooaToon 5.8). Requires Visual Studio 2022 with the C++ Game Development workload.

> **Important**: Copy `UCS/` into **`<YourProject>/Plugins/UCS/`** — **do NOT place pure source directly into `Engine/Plugins/`**, as Unreal Engine refuses to auto-compile engine-directory plugins at startup (`Engine modules cannot be compiled at runtime`).

1. Clone or download this repository and copy the **`UCS/`** folder into **`<YourProject>/Plugins/UCS/`** (verify path `<YourProject>/Plugins/UCS/UCS.uplugin`).
2. If your project is Blueprint-only, add a single empty C++ class from the editor first to convert it to a C++ project, then close the editor.
3. Open your `.uproject` and click **Yes** when prompted to compile `UCSBones` and `UCSBonesEditor` (or generate VS project files and build from your IDE).
4. Open **Edit → Plugins** and ensure **UE Cloth Simulation (UCS) v1.3.8** is enabled.

For full documentation, see [Chinese User Guide (v1.3.8)](Docs/UCS_User_Guide_CN.md) or [English User Guide](Docs/UCS_User_Guide_EN.md).

---

## Technical Overview

- **Version**: `v1.3.8` (Chinese localized editor UI & baking workflow)
- **Code Modules**: `UCSBones` (Runtime), `UCSBonesEditor` (UncookedOnly / Editor)
- **Supported Engine**: Official Unreal Engine 5.8 (Windows x64) and compatible UE 5.8 source builds
- **1.3.8 validation**  Both modules were compiled and loaded in MooaToon 5.8.4 Win64 Editor. Animation baking was checked. Game Development and Shipping builds on stock UE have not been revalidated for this revision.
- **Third-Party Dependencies**: None (100% native Unreal Engine C++)

---

## Support

For bug reports, questions, or feature requests, please open an issue on [GitHub Issues](https://github.com/vsmmvs/UE-Cloth-Simulation/issues).
