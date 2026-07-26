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

- The groom builder produces a well-formed groom — unit tests, including that every
  strand root lands on the scalp it is skinned to (the usual reason authored hair floats
  off a head), and that this module's Jolt factory has the hair types registered.
- The gem builds and links against `Gem::Atom_RHI_DX12.Interface`.

**Compiles and links, but has not been observed working:**

- The device handoff itself. An earlier revision of this README claimed it was proven;
  it was not. The first attempt to enter game mode crashed *before* reaching it, in
  `RegisterHair`, on this module's null `JPH::Factory::sInstance` — see
  `JoltHairJoltRuntime.h`. That is fixed and covered by a test, but nothing has yet
  reported back from `ComputeSystemDX12::Initialize` or `HairShaders::Init`, so treat
  those as untested. `JoltHairComputeSystem::Init` reports which step failed.

**Not yet verified — needs a running editor with a DX12 renderer:**

- That strands actually simulate and collide on screen. Everything from the device
  handoff onward needs a GPU, so no unit test reaches it. Open the demo level and press
  Ctrl+G.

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
