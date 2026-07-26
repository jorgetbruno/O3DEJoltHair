# Jolt Hair (experimental)

GPU strand-based hair using Jolt's hair solver, running on Atom's DirectX 12 device.

This is **milestone one of three**, and it is deliberately narrow. Its purpose is to
prove the parts that were unknown before any of the graphics work is written. What it
proves, it proves by running; what it does not do is listed at the bottom rather than
implied to be nearly finished.

## Why this is a separate gem

The JoltPhysics gem has **no dependency on Atom**, and that is worth keeping. Hair
unavoidably needs one — it runs on the renderer's GPU device. Folding it in would put a
renderer dependency on every consumer of the physics gem, including dedicated servers
that have no GPU at all, in exchange for a feature Jolt itself still marks work in
progress.

Instead this gem reaches the backend the way `JoltBuoyancy` and `JoltSoftBody` already
do, through `JoltPhysicsSystemRequests`. That bus exists for exactly this: it hands back
a `JPH::PhysicsSystem*` for a scene, or null when the scene belongs to another physics
backend, so an extension gem does no harm in a project not running Jolt.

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

## What is actually simulated

There is no hair asset pipeline in O3DE, and writing one is a larger job than the
simulation it would feed. So `JoltHairGroomBuilder` generates a groom from numbers: a
rectangular scalp patch of two triangles, a grid of strands hanging from it, one joint,
uniform skin weights. Enough to watch hair swing, collide and settle. Not a way to ship
a character.

Jolt's own sample loads a groom, a scalp mesh, a skeleton and per-vertex skin weights
from binary assets, which is the shape the real thing takes.

## Demo level

`JoltPhysicsTest/Levels/Hair/Hair.prefab` — six entities in a row in front of the camera:

| Entity | Shows |
|---|---|
| `Hair_Default` | the defaults, hanging free |
| `Hair_LongSoft` | long, lightly damped — the one that visibly swings |
| `Hair_ShortStiff` | short, heavily damped — the control, barely moves |
| `Hair_Dense` | 576 strands, for cost rather than behaviour |
| `Obstacle_ConvexBox` | a 1 m box with a **convex hull** collider |
| `Hair_OverObstacle` | a wide patch draped over that box |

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

**Proven by running:**

- Atom's D3D12 device is accepted by Jolt's compute backend, and the hair shaders load
  against it.
- The gem builds and links against `Gem::Atom_RHI_DX12.Interface`.
- The groom builder produces a well-formed groom — five unit tests, including that every
  strand root lands on the scalp it is skinned to, which is the usual reason authored
  hair floats off a head.

**Not yet verified — needs a running editor with a DX12 renderer:**

- That strands actually simulate and collide on screen. Everything downstream of the
  device handoff needs a GPU, so no unit test reaches it. Drop a Jolt Hair component on
  an entity in a level and look.

**Deliberately not done in this milestone:**

- *Rendering.* Strands are drawn as debug lines, which means reading every strand back
  from the GPU each frame — the one thing GPU hair exists to avoid. This is the honest
  cost of seeing the simulation before the renderer exists, and `DrawStrands` is exactly
  what milestone two deletes: `Hair::GetRenderPositionsCB()` hands back a compute buffer
  whose `ID3D12Resource` an Atom pass can bind directly.
- *Vulkan.* Jolt has a VK compute backend; Atom's Vulkan RHI would need the equivalent
  device handle. Until then the gem builds to nothing off Windows.
- *Assets.* See above.
- *Frame synchronisation.* Jolt owns a compute queue on a device Atom is also driving.
  Milestone one submits and waits, which is safe and slow. Overlapping the two properly
  is where the real work is, and where the real bugs will be.

## Milestones

1. **This.** Device handoff, compute dispatch, physics coupling — proven, drawn as debug
   lines.
2. Keep it on the GPU: bind the render positions buffer into an Atom pass, expand strands
   to camera-facing ribbons, shade them.
3. Assets, an editor component mode, and skinning to a real skeleton.
