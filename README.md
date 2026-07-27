# Jolt Hair (experimental)

GPU strand-based hair using Jolt's hair solver, running on Atom's DirectX 12 device.

Strands simulate on the GPU and render as lit ribbons, with the data never touching the
CPU. **Milestones one and two are done and observed running; milestone three is
partway.** What is proven, is proven by running — the [Status](#status) section separates
what has been watched in the editor from what has only been built and unit-tested, and
what is not done is listed rather than implied to be nearly finished.

This is an experiment. Jolt itself still marks the hair solver work in progress.

## Why this is a separate gem

The **JoltPhysics gem** — <https://github.com/jorgetbruno/JoltPhysics/tree/main> — has
**no dependency on Atom**, and that is worth keeping. Hair unavoidably needs one: it runs
on the renderer's GPU device. Folding it in would put a renderer dependency on every
consumer of the physics gem, including dedicated servers that have no GPU at all, in
exchange for a feature that is still an experiment.

Instead this gem reaches the backend the way `JoltBuoyancy` does, through
`JoltPhysicsSystemRequests`. That bus exists for exactly this: it hands back a
`JPH::PhysicsSystem*` for a scene, or null when the scene belongs to another physics
backend, so an extension gem does no harm in a project not running Jolt.

(The `JoltSoftBody` gem used to be the other example here. Soft bodies *own* bodies
rather than perturbing someone else's, so they moved inside the physics gem — the same
dividing line that keeps hair out here.)

Note there is no `.Servers` alias in the build. That is the payoff.

## How it reaches the GPU

The integration hinges on one design decision upstream: **Jolt's DX12 compute backend
takes an existing `ID3D12Device` rather than creating one.** Atom publishes its device,
so the two share it. A second device would mean copying every simulated strand across
the PCI bus each frame to render it.

    Atom            AZ::DX12::GetDeviceNativeHandle(RHI::Device&)  ->  ID3D12Device5*
    Jolt compute    ComputeSystemDX12::Initialize(ID3D12Device*)
    Jolt hair       HairShaders::Init(ComputeSystem*)
    Physics         JoltPhysicsSystemRequests::GetNativePhysicsSystem(sceneHandle)
    Simulation      Hair::Update(dt, jointToHair, joints, physicsSystem, shaders, cs, queue)

`JoltHairComputeSystem` owns the first three. It is deliberately lazy and failure is
expected, not exceptional: O3DE also ships a Vulkan RHI, and a project running it has no
D3D12 device to lend. In that case the gem reports why once and does nothing.

### Files it needs beside the gem's DLL

Two, and the build deploys both — neither is in place by default, and missing either
leaves the gem inert with a message naming the file and both places it looked:

- **`JoltHairShaders/*.dxil`** — Jolt's precompiled compute shaders. `ComputeSystem`
  has *no* default shader loader (it asserts "Override this function"), and the shaders
  live in the fetched Jolt source tree, which a shipped binary cannot read from.
- **`dxcompiler.dll`** — Jolt compiles nothing at runtime, but reads the shaders'
  reflection data through DXC to work out their binding slots. O3DE ships the DLL only
  under `bin/.../Builders`, which is not on any search path Jolt's
  `LoadLibraryA("dxcompiler.dll")` consults.

Both are copied by `ly_add_target_files` in the gem's `CMakeLists.txt`, and resolved at
runtime **relative to the gem's own DLL, not the executable**. The distinction is load-
bearing: with an installed engine, the editor runs from the engine's `bin` while gem
modules load from the project's, so anything resolved against the executable looks in a
folder this gem never deploys to — which is exactly how the first attempt failed. The
DLL is pre-loaded by absolute path so that Jolt's own relative `LoadLibraryA` finds it
already in the process.

A missing source for either is a configure-time **warning**, never an error — this gem
is an experiment and should not be able to stop a project building.

### Jolt's globals are per module

Worth stating separately, because it has now bitten this gem twice. Jolt is statically
linked into every module that uses it, so **each module owns its own copy of Jolt's
globals** — and two of them start null:

- the five allocation function pointers (`JoltHairAllocator`)
- `JPH::Factory::sInstance` (`JoltHairJoltRuntime`)

The JoltPhysics gem setting them up does nothing for this module. Missing the factory
was an access violation inside `Factory::Find` on the first tick of game mode, a long
way from anything that looks like hair. `JPH::Trace` and `JPH::AssertFailed` are the
exception — those default to harmless stubs, so they are not a hazard.

They also have to come *down* while the AZ allocators are still alive, which is why both
module destructors call `JoltHairJoltRuntime::Shutdown()` rather than leaving it to
static destruction.

## What is actually simulated

There is no hair asset pipeline in O3DE, and writing one is a larger job than the
simulation it would feed. So `JoltHairGroomBuilder` generates grooms, two ways:

- **Procedural patch** — a rectangular scalp of two triangles, a grid of strands hanging
  from it, one joint, uniform skin weights. Enough to watch hair swing, collide and
  settle.
- **Entity render mesh** (milestone three) — the entity's own render geometry, gathered
  through `AzFramework::VisibleGeometryRequestBus` (the same bus the physics gem's mesh
  collider bakes from), becomes the scalp. Strand roots are sampled uniformly by surface
  area — deterministically, so a level grows the same fur every load — and each strand
  grows out along its triangle's face normal; Jolt's gravity preload sags it from there.
  Fur on anything with a Mesh component. The mesh asset loads asynchronously, so the
  component retries until geometry appears, then gives up with a reason.

Neither is a way to ship a character.

Jolt's own sample loads a groom, a scalp mesh, a skeleton and per-vertex skin weights
from binary assets, which is the shape the real thing takes.

## Demo level

`JoltPhysicsTest/Levels/Hair/Hair.prefab` — a row of subjects in front of the camera:

| Entity | Shows |
|---|---|
| `Hair_Default` | the defaults, hanging free |
| `Hair_LongSoft` | long, lightly damped — the one that visibly swings |
| `Hair_ShortStiff` | short, heavily damped — the control, barely moves |
| `Hair_Dense` | 576 strands, for cost rather than behaviour |
| `Obstacle_ConvexBox` | a 1 m box with a **convex hull** collider |
| `Hair_OverObstacle` | a wide patch draped over that box |
| `FurryBall_MeshGroom` | a shader ball with 700 strands grown from its own render mesh |

**Press Ctrl+G.** The viewport shows the rest pose only; nothing moves until game mode,
because simulating needs the GPU compute path.

Two things about that obstacle are worth knowing, because they are limitations of the
solver rather than of this gem:

- **Jolt hair only collides with `ConvexHullShape`** (`Hair.cpp` tests the sub-type
  explicitly, and the class comment lists other shapes as missing). That is why the
  obstacle uses a mesh collider baked to Convex and not a box collider — and why the
  ground plane, which is a box collider, will **not** stop hair. Strands falling through
  the floor is expected, not a bug.
- The obstacle's collider bakes its hull from the render mesh when the component
  activates. If the model asset had not finished loading, the hull will be empty; press
  **Bake from render mesh** on the collider to rebuild it.

## Status

**Proven by unit test (11 tests):**

- Both groom builders produce well-formed grooms, including that every strand root lands
  on the scalp it is skinned to (the usual reason authored hair floats off a head), that
  a mesh-sourced groom is deterministic — the same mesh and count grow identical fur, so
  a level does not reshuffle its hair on every load — and that a mesh with no surface
  area is rejected rather than grown from.
- This module's Jolt factory has the hair types registered (regression cover for the
  crash below).
- The gem builds and links against `Gem::Atom_RHI_DX12.Interface`.

**Proven in the editor (observed 2026-07-26, installed engine, DX12):**

- The full chain: Atom's device handed to Jolt's compute backend, the hair shaders
  loaded, and strands simulating in game mode in the demo level. It took three rounds
  to get here, each documented above and in the git history: this module's null
  `JPH::Factory::sInstance` (crash), the undeployed `dxcompiler.dll` and shaders
  (inert), and resolving those files against the executable instead of the gem's DLL
  (still inert under an installed engine). All three now have regression cover or a
  message that names the failing step.

**Milestone two — observed working in the editor (2026-07-26): five hair patches
rendering as GPU ribbons at ~120 fps, strand data never touching the CPU:**

- *GPU ribbon rendering.* `JoltHairFeatureProcessor` draws the strands straight from
  the GPU: after `Hair::Update` (which ends in `ExecuteAndWait`, leaving the queue idle
  and every buffer decayed to `D3D12_RESOURCE_STATE_COMMON`), the solver's render
  positions are copied GPU-to-GPU into an Atom pool buffer on Jolt's own compute queue —
  no barriers, no cross-queue fences, no PCIe readback. A vertex-pulling shader
  (`Assets/Shaders/JoltHairStrands.azsl`, verified compiling through
  AssetProcessorBatch) expands each segment into a camera-facing ribbon from that
  buffer plus a static segment-index buffer, with Kajiya-Kay shading, and the draw goes
  into the existing `auxgeom` draw list so no pass or pipeline work was needed. The
  debug-line readback survives only as the fallback (`GPU ribbons` off, or any setup
  failure — every failure path warns and falls back rather than going blank).

**Milestone three — built and unit-tested, not yet watched in the editor:**

- *Scene-lit shading.* The ribbon shader takes its light from `SceneSrg`'s first
  directional light rather than a hard-coded vector, so rotating the level's sun changes
  how the hair is lit. Direction and colour balance only — **never the lux magnitude**,
  because the auxgeom pass draws *after* tonemapping and a physical intensity would blow
  out by orders of magnitude. A scene with no sun falls back to the old fixed vector.
  Verified as far as it can be without a screenshot: the shader compiles against the
  scene SRG through AssetProcessorBatch, zero failures.
- *Grooms from render meshes.* See above. The `FurryBall_MeshGroom` entity in the demo
  level is the thing to look at.

**Deliberately not done yet:**
- *Vulkan.* Jolt has a VK compute backend; Atom's Vulkan RHI would need the equivalent
  device handle. Until then the gem builds to nothing off Windows.
- *Assets.* No DCC groom pipeline. See above.
- *Skinning to a real skeleton.* Needs an EMotionFX actor to skin to; the scalp's skin
  weights are uniform and its single joint is the identity.
- *Frame synchronisation.* Jolt owns a compute queue on a device Atom is also driving.
  The gem submits and waits, which is safe and slow. Overlapping the two properly is
  where the real work is, and where the real bugs will be — and it is blocked at the
  source: `Hair::Update` ends in `ExecuteAndWait` internally, so the wait is not this
  gem's to remove.

## Milestones

1. **Done and observed.** Device handoff, compute dispatch, physics coupling — strands
   simulating, drawn as debug lines.
2. **Done and observed.** Strands render from the GPU buffer as shaded camera-facing
   ribbons via a feature processor and the auxgeom draw list; the debug-line readback is
   now only a fallback.
3. **Partway.** Done and unit-tested: scene-lit shading, and grooms grown from any
   entity's render mesh. Still open: DCC groom assets, skinning to a real skeleton, a
   dedicated material/pass instead of borrowing `auxgeom`, and the compute/frame overlap
   — the last one blocked upstream rather than unstarted.
