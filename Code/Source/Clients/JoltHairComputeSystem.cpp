#include <Clients/JoltHairComputeSystem.h>

#include <AzCore/Debug/Trace.h>
#include <AzCore/IO/FileIO.h>
#include <AzCore/IO/Path/Path.h>
#include <AzCore/IO/SystemFile.h>
#include <AzCore/Utils/Utils.h>

#include <Atom/RHI/Factory.h>
#include <Atom/RHI/RHISystemInterface.h>

#if defined(AZ_PLATFORM_WINDOWS)
#include <Atom/RHI.Interface/DX12/RHIDX12Interface.h>
#endif

#include <Clients/JoltHairJoltRuntime.h>

#include <Jolt/Compute/DX12/ComputeSystemDX12.h>

namespace JoltHair
{
    JoltHairComputeSystem::~JoltHairComputeSystem()
    {
        Shutdown();
    }

    void* JoltHairComputeSystem::FindAtomD3D12Device(AZStd::string& outFailureReason)
    {
#if defined(AZ_PLATFORM_WINDOWS) && defined(JPH_USE_DX12)
        auto* rhiSystem = AZ::RHI::RHISystemInterface::Get();
        if (rhiSystem == nullptr)
        {
            outFailureReason = "no RHI is running (a headless server or a tool without a renderer)";
            return nullptr;
        }

        AZ::RHI::Device* device = rhiSystem->GetDevice();
        if (device == nullptr)
        {
            outFailureReason = "the RHI has no device";
            return nullptr;
        }

        // Only the DX12 RHI answers this. Asking a Vulkan device for a D3D12 handle is
        // not a question with an answer, so the RHI's own name is checked first rather
        // than casting and hoping.
        if (!AZ::RHI::Factory::IsReady())
        {
            outFailureReason = "the RHI factory is not ready";
            return nullptr;
        }
        const AZ::Name apiName = AZ::RHI::Factory::Get().GetName();
        if (apiName != AZ::Name("dx12"))
        {
            outFailureReason =
                AZStd::string::format("Atom is running the '%s' RHI; only DirectX 12 is wired up", apiName.GetCStr());
            return nullptr;
        }

        ID3D12Device5* nativeDevice = AZ::DX12::GetDeviceNativeHandle(*device);
        if (nativeDevice == nullptr)
        {
            outFailureReason = "the DX12 RHI returned a null device";
            return nullptr;
        }
        return nativeDevice;
#else
        outFailureReason = "built without Jolt's DirectX 12 compute backend";
        return nullptr;
#endif
    }

    bool JoltHairComputeSystem::LoadShader(
        const char* name, JPH::Array<JPH::uint8>& outData, JPH::String& outError)
    {
        const AZ::IO::FixedMaxPath shaderPath =
            AZ::IO::FixedMaxPath(AZ::Utils::GetExecutableDirectory()) / ShaderSubdirectory / name;

        AZ::IO::SystemFile file;
        if (!file.Open(shaderPath.c_str(), AZ::IO::SystemFile::SF_OPEN_READ_ONLY))
        {
            // Almost always a deployment problem rather than a code one, so the message
            // names the file it wanted and where it looked.
            outError = (AZStd::string::format(
                "could not open '%s' - Jolt's compiled compute shaders were not deployed next to the executable",
                shaderPath.c_str())).c_str();
            return false;
        }

        const AZ::u64 length = file.Length();
        outData.resize(static_cast<size_t>(length));
        const AZ::u64 read = file.Read(length, outData.data());
        file.Close();

        if (read != length)
        {
            outError = (AZStd::string::format("'%s' ended early", shaderPath.c_str())).c_str();
            return false;
        }
        return true;
    }

    bool JoltHairComputeSystem::Init()
    {
        if (m_initAttempted)
        {
            return IsReady();
        }
        m_initAttempted = true;

#if defined(AZ_PLATFORM_WINDOWS) && defined(JPH_USE_DX12)
        void* nativeDevice = FindAtomD3D12Device(m_failureReason);
        if (nativeDevice == nullptr)
        {
            return false;
        }

        // This module's own Jolt factory and type registrations, without which
        // registering the hair types dereferences a null Factory::sInstance. See
        // JoltHairJoltRuntime.h.
        JoltHairJoltRuntime::EnsureInstalled();

        JPH::Ref<JPH::ComputeSystemDX12> computeSystem = new JPH::ComputeSystemDX12();
        // Before Initialize: ComputeSystem ships no default loader, and CreateComputeShader
        // is called the moment the hair shaders load.
        computeSystem->mShaderLoader = &JoltHairComputeSystem::LoadShader;

        JPH::ComputeSystemResult result;
        if (!computeSystem->Initialize(static_cast<ID3D12Device*>(nativeDevice), result) || result.HasError())
        {
            const AZStd::string joltError = result.HasError() ? result.GetError().c_str() : "unknown error";
            if (joltError.contains("dxcompiler"))
            {
                // Jolt reads its precompiled shaders' reflection data through DXC, so
                // the DLL is required even though nothing is compiled at runtime. O3DE
                // ships one, but only under Builders, which is not on the executable's
                // search path - the gem's build copies it next to the binary.
                m_failureReason =
                    "dxcompiler.dll was not found next to the executable. It is deployed by the JoltHair "
                    "build; a clean rebuild of the JoltHair target should restore it";
            }
            else
            {
                m_failureReason = AZStd::string::format(
                    "Jolt could not start its DirectX 12 compute backend on Atom's device: %s", joltError.c_str());
            }
            return false;
        }

        JPH::ComputeQueueResult queueResult = computeSystem->CreateComputeQueue();
        if (queueResult.HasError())
        {
            m_failureReason =
                AZStd::string::format("Jolt could not create a compute queue: %s", queueResult.GetError().c_str());
            return false;
        }

        // Shaders load from Jolt's precompiled DXIL, so this is where a Jolt version
        // whose shaders do not match its C++ side would surface.
        m_hairShaders.Init(computeSystem);

        m_computeSystem = computeSystem;
        m_computeQueue = queueResult.Get();
        return true;
#else
        m_failureReason = "built without Jolt's DirectX 12 compute backend";
        return false;
#endif
    }

    void JoltHairComputeSystem::Shutdown()
    {
        // Order matters: the shaders and the queue were created by the compute system
        // and hold device resources, so they go first.
        m_hairShaders = JPH::HairShaders();
        m_computeQueue = nullptr;
        m_computeSystem = nullptr;
        m_initAttempted = false;
        m_failureReason.clear();
    }
} // namespace JoltHair
