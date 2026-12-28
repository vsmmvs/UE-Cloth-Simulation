# UE Cloth Simulation (UCS) — User Guide (v1.3.8)

UE Cloth Simulation (UCS) provides real-time **Bone Cloth**, **Bone Spring**, **Mutual Bone-Chain Collision**, and **Skeletal Mesh Cloth** authoring and simulation for Unreal Engine 5.8 (Windows x64).

- For hair, ribbons, tails, or bone-driven skirts, read **Sections 1, 2, 4, and 5**.
- For skinned garment meshes (skirts, sleeves, capes), read **Sections 1, 3, 4, and 6**.
- Both bone cloth and mesh cloth can run simultaneously on the same character.

---

## Notes for v1.3.8

- Rebuild both modules, then compile the Animation Blueprint. Existing node settings carry over.
- For ribbons contacting a sheet, check the bind-pose clearance and both thickness curves. The segment solver reduces the target gap near pinned ends. Short chains may never reach the full gap.
- With edge contacts enabled, triangulated bone cloth attempts to recover from extreme segment stretch and compression. If the pinned root itself enters a capsule, check the input pose, skin binding and collider placement.
- For nonplanar surfaces using AutomaticProximity, severe triangle flattening accompanied by abrupt twist can trigger a brief orientation correction on non-root bones. Particle trajectories are unchanged.

## Notes for v1.3.4

Fixes a preview-only failure after recompiling an open Animation Blueprint. During EditorPreview initialization, UCS restores the generated pairing data from the new class defaults. The runtime path and authored node settings are unchanged.

For bone cloth, direct pairs between a chain without faces and a triangulated surface now test segment interiors and use the reference pose to select the contact side. Existing surface pairs keep their previous solver. Rebuild both modules together.

Compile the Animation Blueprint and select a node in its preview to see direct partners, including incoming references. A → B and B → C do not create A ↔ C. Add A or C to the other node’s list for that contact. The list shows compiled pairs. Yellow spheres show particle radii.

A chain paired to a single sheet in a stack keeps the existing coupled response when the chain capsule clears the sheet at bind. Multiple linked sheets or an overlapping capsule use the segment solver. The side table is limited to 1 MiB per group and 32,768 triangles per sheet. Larger inputs fall back to the existing solver.

## Notes for v1.3.3

Bone cloth now batches bounds tests and contact activation and indexes small surface pairs directly. Body collision reuses conservative bounds within one solve and checks again when endpoints leave the region. Existing thickness, substep and convergence settings apply. Rebuild both runtime and editor modules together.

## Notes for v1.3.2

Bone cloth thickness is a per-side radius. Local bind clearance limits the combined target with extra room near free ends. Inspect the skinned mesh in motion because small radii can still allow intersections. Bake a full copy first. Changing sample rate in overwrite mode resamples all bone tracks. Check the compressed result separately.

## 1. Installation & Setup

1. Install **UE Cloth Simulation (UCS)** from Fab (or copy the `UCS` folder into `<YourProject>/Plugins/UCS/UCS.uplugin`).
2. Open your project in **Unreal Engine 5.8 (Win64)**.
3. Open **Edit → Plugins**, search for **UE Cloth Simulation (UCS)**, enable it, and restart the editor.
4. Verify installation:
   - In an Animation Blueprint **AnimGraph**, search for **UCS Bone Cloth** / **UCS Bone Dynamics**.
   - In an Actor Blueprint **Add Component** menu, search for **UCS Mesh Cloth Component**.

> **Note:** Garment assets, physics presets, and collider Physics Assets created with UCS live inside your project's `Content/` folder and migrate cleanly with standard Unreal Asset Migration.

---

## 2. Bone Cloth & Bone Spring Setup

1. Open an Animation Blueprint targeting a Skeleton with simulated child bone chains.
2. Connect the pose chain in **AnimGraph**:
   `Source Pose → Local To Component → UCS Bone Cloth → Component To Local → Output Pose`
3. Select the **UCS Bone Cloth** node and configure **Bone Setup**:
   - **Cloth Mode**: Choose **Bone Cloth** (chain simulation for hair, capes, ribbons, skirts) or **Bone Spring** (local soft-body bounce around the animated pose).
   - **Root Bones**: Add the starting bone of each chain (keep at least one movable child bone for Bone Cloth).
   - **Connection Mode**:
     - *Line*: Parent–child chains only.
     - *Sequential Open Mesh* / *Sequential Loop Mesh*: Connects adjacent chains in list order (open or looped, e.g., skirts).
     - *Automatic Proximity Mesh*: Auto-links nearby chains.
   - **Fixed Bones**: Pin interior anchor bones to the animated pose.
   - **Excluded Branches**: Skip listed bones and their descendants.
   - Enable **Debug → Draw Simulated Bones** to inspect active particles and cross-links.
4. Compile and save the Animation Blueprint, assign it to your character's Skeletal Mesh Component, and test with turns and sudden stops.

### 2.1 Mutual Collision Between Bone Cloth & Bone Spring Nodes

Multiple **UCS Bone Cloth** / **UCS Bone Spring** nodes on the same connected pose chain can collide with each other while keeping each node's own physics parameters:

1. Give each participating node a distinct **Node Comment** (the node's own comment bubble, not a comment box). Only nodes with a non-empty comment appear in the mutual collision picker.
2. On one node, enable **Collision → Enable Mutual Collision**.
3. Expand **Mutual Collision Settings → Other Bone Cloth Nodes**, click **+**, and pick target nodes by their comment label. (Relationships only need to be added on one side; duplicates are merged automatically.)
4. Set **Surface Thickness** (start around `0.5 cm` per side for hair/skirts), **Thickness Depth Multiplier**, and **Cloth Mass**.
5. Compile and save. Both **Bone Cloth ↔ Bone Cloth**, **Bone Cloth ↔ Bone Spring**, and **Bone Spring ↔ Bone Spring** pairs are supported.

> **Scope:** Mutual collision supports nodes on the same Skeletal Mesh Component along the same connected pose chain (not across animation blend branches or separate Skeletal Mesh Components). Fixed root bones may be shared, but active simulated bones must not be driven by two nodes simultaneously.

---

## 3. Skeletal Mesh Cloth Authoring

1. **Create a Mesh Cloth Asset (LOD0)**:
   - *From Section Selection*: Open the Skeletal Mesh, enable **Section Selection**, right-click the garment surface, and choose **Create UCS Mesh Cloth** → select the entire section or a specific connected **Island**.
   - *From FBX Mesh Names*: Right-click the Skeletal Mesh in the Content Browser and choose **Create UCS Cloth from FBX Mesh → \<Mesh Name\>** (requires the original FBX link in Import Settings).
2. **Paint Proxy Weights**:
   - Open the created **UCS Mesh Cloth Asset** and click **Open Mesh Proxy Painter**.
   - Toggle **Paint on Proxy** and adjust **Simplification Distance (Lower = Denser)** to control proxy resolution.
   - Click **Fill Move**, switch to the **Fixed** brush, and paint yellow fixed anchors along the waistband / shoulder line / cuff root (keep blue **Move** vertices on the free cloth area; use **Invalid** to exclude regions). Every movable island must connect to at least one Fixed vertex.
   - Controls: `LMB` Paint · `RMB` Orbit · `MMB` Pan · `Wheel` Zoom · `Ctrl+Z` Undo · `Ctrl+Y` Redo · `Ctrl+S` Save.
   - Click **Save Garment**.
3. **Equip on a Character**:
   - Open your character Actor Blueprint and add **UCS Mesh Cloth Component**.
   - Under **UCS → Auto Equip**, assign **Default Garment** (your saved Mesh Cloth Asset) and optionally a **Physics Preset**.
   - Leave **Target Mesh Component Name** empty if the Actor has only one Skeletal Mesh Component; otherwise enter the target component's name.
   - Compile, save, and press Play.
4. **Runtime Swapping & Modular Garments**:
   - Call **Equip Garment** (for garments part of the body mesh) or **Equip Modular Garment** (for separate skeletal mesh garments sharing matching bone paths and bind poses).
   - Call **Unequip Garment** to detach. Only one active slot/deformer may write to a given Skeletal Mesh Component at a time.

---

## 4. Authoring Static Body Colliders

1. Right-click the character Skeletal Mesh in the Content Browser and select **Create UCS Collider Asset**. This creates an empty Physics Asset (0 shapes, 0 constraints) so your ragdoll Physics Asset remains untouched.
2. In the Physics Asset Editor toolbar, click **Add UCS Collider**:
   - Choose **Bound Bone**.
   - Optionally check **Also Add Mirrored Collider on Opposite Bone** (auto-matches standard Left/Right bone naming, or select an opposite bone manually).
   - Click **Add Sphere**, **Add Capsule**, or **Add Tapered Capsule**.
3. Fine-tune center, rotation, radii, and length in the Details panel (mirrored pairs stay synchronized on edit and undo).
4. Assign the Physics Asset:
   - **Bone Cloth / Spring**: Add under **Collision → Static Colliders** on the AnimGraph node.
   - **Mesh Cloth**: Add under **Collision → Static Colliders** on the **UCS Mesh Cloth Asset**, then enable **Preview Colliders** inside the Mesh Proxy Painter to inspect green collider overlays.

---

## 5. Key Bone Node Parameters

- **Gravity / Wind Acceleration (`cm/s²`)**: World-space forces. Default gravity is `(0, 0, -981)`.
- **Gravity Falloff (`0–1`)**: Reduces effective gravity near the reset orientation (`1` = zero gravity at rest pose, half at 90°, full at 180°).
- **Damping & Damping Depth Curve**: Controls velocity decay along normalized chain depth (`0` = root, `1` = longest chain tip).
- **Angle Restoration Stiffness / Velocity Attenuation / Angle Limit**: Pulls chains toward the animated pose and constrains max angular deflection (`0–180°`), each supporting depth curves.
- **Distance Stiffness / Tether Compression / Cross-Chain Stiffness**: Maintains segment lengths, root-to-particle compression, and lateral chain spacing.
- **Spring Power / Limit Distance / Normal Axis / Normal Limit Ratio / Spring Noise**: Controls Bone Spring dynamics.
- **Particle Radius / Radius Depth Multiplier / Edge Contacts / Friction**: Controls static collider contacts.
- **Simulation Frequency (`30–150 Hz`) & Max Substeps Per Frame (`1–5`)**: Fixed-timestep stability controls.
- **Teleport Distance / Stabilization Time / Blend Weight**: Handles camera cuts/teleports and smooth pose blending.
- **Presets**: Use **Preset → Save Current Parameters as New Preset** and **Apply Selected Preset** to share tuning across nodes.

---

## 6. Mesh Cloth Physics Presets, Culling & Runtime Controls

Create a **Data Asset → UCS Mesh Cloth Physics Preset** to override simulation tuning without re-baking the garment:

| Parameter | Default | Notes |
|---|---:|---|
| Gravity | `5` | Acceleration magnitude in **m/s²** (multiplied by 100 internally into cm/s²). |
| Gravity Falloff | `0` | Orientation-based gravity attenuation (`0–1`). |
| Bending Stiffness | `1` | Resistance to proxy surface folding. |
| Distance Stiffness | `1` | Resistance to edge stretching (supports Depth Curve). |
| Angle Restoration Stiffness | `0.2` | Return strength toward animated pose (supports Depth Curve). |
| Limit Angle | `60°` | Max deviation angle when angle limits are enabled (supports Depth Curve). |
| Backstop Distance | `0 m` | Backstop clearance along surface normal (supports Depth Curve). |
| Damping | `0.1` | Per-step motion damping (supports Depth Curve). |
| Particle Radius | `0.02 m` | Contact radius in **meters** (`0.02` = 2 cm; supports Depth Curve). |
| Max Distance | `0.3 m` | Max offset from skinned surface in **meters** (supports Depth Curve). |

**Runtime Blueprint Controls on `UCS Mesh Cloth Component`:**
- `Set Simulation Preset`, `Set External Acceleration`, `Set Simulation Time Scale`, `Reset Simulation`, `Set Writeback Paused`.
- **Stop Motion**: Set **Presentation Frame Rate** > 0 for stepped cloth updates, or record/playback with `Begin Take Recording` / `Finish Take Recording`.
- **Visibility & Distance Culling**: Configure **Check Visibility**, **Max Simulation Distance**, **Distance Fade Ratio**, **Cull Mode (`Keep`/`Reset`)**, **Recovery Time**, and **Keep Shadow Casters**.

---

## 7. Troubleshooting

- **Nodes or component not found**: Verify the plugin is enabled in **Edit → Plugins** and restart the editor. Ensure the plugin path is `Plugins/UCS/UCS.uplugin` (not nested in an extra folder).
- **Bone chains do not move**: Verify the Skeletal Mesh uses the Animation Blueprint, root bones have child bones not excluded, and **Blend Weight** > 0. Enable **Draw Simulated Bones**.
- **Mesh cloth falls off or fails to equip**: Check `State` and `LastError` on the component. Ensure every active cloth island has both Fixed and Move vertices, only one slot drives the mesh, and your garment's parent material enables **Used with Mesh Deformer** if prompted in the log.
- **Colliders have no effect or float too far**: Check bound bone names, collider radii (cm), and mesh cloth particle radius (meters: `0.02` = 2 cm).
- **Packaged game missing assets**: Reference your Mesh Cloth Assets, Physics Presets, and Collider Physics Assets directly from cooked Blueprints/Levels so Unreal Cook includes them.
