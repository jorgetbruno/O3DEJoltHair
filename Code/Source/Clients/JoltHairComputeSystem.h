#pragma once

#include <AzCore/IO/Path/Path.h>
#include <AzCore/std/string/string.h>

namespace AZ::RPI
{
    class Buffer;
}

#include <Jolt/Jolt.h>
#include <Jolt/Core/Reference.h>
#include <Jolt/Compute/ComputeSystem.h>
#include <Jolt/Physics/Hair/HairShaders.h>

namespace JoltHair
{
    //! Runs Jolt's hair compute shaders on Atom's graphics device.
    //!
    //! Jolt's DX12 compute backend takes an existing ID3D12Device rather than creating
    //! one, which is what makes this possible at all: Atom publishes its device through
    //! AZ::DX12::GetDeviceNativeHandle, and the two then share it. A second device would
    //! mean copying every simulated strand across the PCI bus each frame to render it.
    //!
    //! One instance is enough for a process - the compute system and the compiled
    //! shaders are stateless with respect to any individual head of hair, and Jolt
    //! documents HairShaders as shareable - so this is owned by the gem's system
    //! component and handed to each hair instance.
    //!
    //! Initialization is deliberately lazy and failure is expected, not exceptional:
    //! O3DE also ships a Vulkan RHI, and a project running it (or a headless server
    //! running no RHI at all) has no D3D12 device to lend. In that case IsReady() stays
    //! false, the gem does nothing, and the reason is reported once.
    class JoltHairComputeSystem
    {
    public:
        JoltHairComputeSystem() = default;
        ~JoltHairComputeSystem();

        JoltHairComputeSystem(const JoltHairComputeSystem&) = delete;
        JoltHairComputeSystem& operator=(const JoltHairComputeSystem&) = delete;

        //! Brings up the compute system on Atom's device and loads the hair shaders.
        //! Safe to call repeatedly; only the first call does the work, and a failed
        //! attempt is not retried (a missing RHI does not appear later).
        bool Init();

        //! Releases the queue, shaders and compute system. Must happen before Atom tears
        //! its device down, so the gem's system component does it on Deactivate.
        void Shutdown();

        bool IsReady() const
        {
            return m_computeSystem != nullptr;
        }

        //! Why Init() failed, for reporting once rather than per frame.
        const AZStd::string& GetFailureReason() const
        {
            return m_failureReason;
        }

        JPH::ComputeSystem* GetComputeSystem() const
        {
            return m_computeSystem;
        }

        JPH::ComputeQueue* GetComputeQueue() const
        {
            return m_computeQueue;
        }

        const JPH::HairShaders& GetHairShaders() const
        {
            return m_hairShaders;
        }

        //! Where the gem's build drops Jolt's precompiled compute shaders, relative to
        //! the executable. Kept next to the binary rather than in the asset cache
        //! because they are build output of the engine, not project content.
        static constexpr const char* ShaderSubdirectory = "JoltHairShaders";

        //! Copies a Jolt compute buffer into an Atom buffer, GPU to GPU, on Jolt's own
        //! compute queue - the hand-off that keeps milestone two's strand positions off
        //! the CPU entirely.
        //!
        //! Callable only after Hair::Update, which ends with ExecuteAndWait: the queue
        //! is idle and every buffer has decayed to D3D12_RESOURCE_STATE_COMMON, from
        //! which buffers promote implicitly to COPY_SOURCE / COPY_DEST - so this needs
        //! no barriers and no cross-queue fence. The destination is an Atom pool
        //! suballocation, hence the allocation offset; Atom's own reads happen in
        //! command lists submitted after this returns (it waits), so ordering against
        //! the renderer is by construction, not by synchronisation.
        bool CopyToRhiBuffer(
            JPH::ComputeBuffer* source, AZ::RPI::Buffer* destination, AZ::u64 byteCount,
            AZStd::string& outFailureReason);

    private:
        //! Atom's D3D12 device, or null when it is not running the DX12 RHI. Kept
        //! separate from Init() so the "wrong RHI" case reads as a plain answer rather
        //! than a failure deep in setup.
        static void* FindAtomD3D12Device(AZStd::string& outFailureReason);

        //! Reads one of Jolt's precompiled .dxil shaders from disk.
        //!
        //! ComputeSystem has no default loader - it asserts "Override this function" -
        //! so this is required, not optional. Jolt loads the precompiled DXIL rather
        //! than compiling anything, but it still needs dxcompiler.dll to read the
        //! shader's reflection data and work out its binding slots.
        static bool LoadShader(const char* name, JPH::Array<JPH::uint8>& outData, JPH::String& outError);

        //! The directory this gem's DLL was loaded from, which is where the build
        //! deploys the shaders and dxcompiler.dll.
        //!
        //! NOT the executable directory: with an installed engine, the editor runs from
        //! the engine's bin while gem modules load from the project's - so anything
        //! resolved against the executable looks in a folder this gem never deploys to.
        //! That is exactly how the first run failed. The executable directory is kept
        //! only as a fallback for source-engine builds, where the two coincide.
        static AZ::IO::FixedMaxPath GetThisModuleDirectory();

        //! Loads dxcompiler.dll from this module's directory by absolute path, so that
        //! Jolt's own LoadLibraryA("dxcompiler.dll") - a relative lookup that only
        //! searches the executable's directory and the system paths - finds the module
        //! already loaded and succeeds. Returns false with a reason naming the paths
        //! it tried.
        static bool PreloadDxCompiler(AZStd::string& outFailureReason);

        JPH::Ref<JPH::ComputeSystem> m_computeSystem;
        JPH::Ref<JPH::ComputeQueue> m_computeQueue;
        JPH::HairShaders m_hairShaders;
        AZStd::string m_failureReason;
        bool m_initAttempted = false;
    };
} // namespace JoltHair
