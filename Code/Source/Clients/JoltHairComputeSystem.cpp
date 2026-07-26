#include <Clients/JoltHairComputeSystem.h>

#include <AzCore/Debug/Trace.h>
#include <AzCore/IO/FileIO.h>
#include <AzCore/PlatformIncl.h>
#include <AzCore/std/string/conversions.h>
#include <AzCore/IO/Path/Path.h>
#include <AzCore/IO/SystemFile.h>
#include <AzCore/Utils/Utils.h>

#include <Atom/RHI/Factory.h>
#include <Atom/RHI/RHISystemInterface.h>

#if defined(AZ_PLATFORM_WINDOWS)
#include <Atom/RHI.Interface/DX12/RHIDX12Interface.h>
#endif

#include <Clients/JoltHairJoltRuntime.h>

#include <Atom/RHI/Buffer.h>
#include <Atom/RPI.Public/Buffer/Buffer.h>

#include <Jolt/Compute/DX12/ComputeBufferDX12.h>
#include <Jolt/Compute/DX12/ComputeQueueDX12.h>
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

    AZ::IO::FixedMaxPath JoltHairComputeSystem::GetThisModuleDirectory()
    {
#if defined(AZ_PLATFORM_WINDOWS)
        // The module containing this function, which is the gem DLL (or, monolithic,
        // the executable - in which case this degenerates to the executable directory
        // and is still right).
        HMODULE thisModule = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&JoltHairComputeSystem::GetThisModuleDirectory), &thisModule))
        {
            wchar_t modulePathW[AZ::IO::MaxPathLength] = {};
            if (GetModuleFileNameW(thisModule, modulePathW, AZ::IO::MaxPathLength) > 0)
            {
                AZStd::string modulePath;
                AZStd::to_string(modulePath, modulePathW);
                return AZ::IO::FixedMaxPath(modulePath).ParentPath();
            }
        }
#endif
        return AZ::IO::FixedMaxPath(AZ::Utils::GetExecutableDirectory());
    }

    bool JoltHairComputeSystem::PreloadDxCompiler(AZStd::string& outFailureReason)
    {
#if defined(AZ_PLATFORM_WINDOWS)
        // Already in the process (the editor's own shader tooling may have loaded it)?
        // Then Jolt's relative LoadLibraryA resolves to it and there is nothing to do.
        if (GetModuleHandleW(L"dxcompiler.dll") != nullptr)
        {
            return true;
        }

        const AZ::IO::FixedMaxPath candidates[] = {
            GetThisModuleDirectory() / "dxcompiler.dll",
            AZ::IO::FixedMaxPath(AZ::Utils::GetExecutableDirectory()) / "dxcompiler.dll",
        };
        for (const AZ::IO::FixedMaxPath& candidate : candidates)
        {
            AZStd::wstring candidateW;
            AZStd::to_wstring(candidateW, candidate.c_str());
            if (LoadLibraryW(candidateW.c_str()) != nullptr)
            {
                return true;
            }
        }

        outFailureReason = AZStd::string::format(
            "dxcompiler.dll was not found. Looked in '%s' (this gem's folder, where the JoltHair build deploys "
            "it) and '%s' (the executable's). A clean rebuild of the JoltHair target should restore it.",
            candidates[0].ParentPath().String().c_str(), candidates[1].ParentPath().String().c_str());
        return false;
#else
        outFailureReason = "dxcompiler.dll is a Windows component";
        return false;
#endif
    }

    bool JoltHairComputeSystem::LoadShader(
        const char* name, JPH::Array<JPH::uint8>& outData, JPH::String& outError)
    {
        // The gem's folder first - the executable's only helps on a source-built
        // engine, where the two are the same place.
        const AZ::IO::FixedMaxPath candidates[] = {
            GetThisModuleDirectory() / ShaderSubdirectory / name,
            AZ::IO::FixedMaxPath(AZ::Utils::GetExecutableDirectory()) / ShaderSubdirectory / name,
        };

        AZ::IO::SystemFile file;
        for (const AZ::IO::FixedMaxPath& candidate : candidates)
        {
            if (file.Open(candidate.c_str(), AZ::IO::SystemFile::SF_OPEN_READ_ONLY))
            {
                break;
            }
        }
        if (!file.IsOpen())
        {
            // Almost always a deployment problem rather than a code one, so the message
            // names the file it wanted and both places it looked.
            outError = (AZStd::string::format(
                "could not open '%s' in '%s' or '%s' - Jolt's compiled compute shaders were not deployed",
                name, candidates[0].ParentPath().String().c_str(),
                candidates[1].ParentPath().String().c_str())).c_str();
            return false;
        }

        const AZ::u64 length = file.Length();
        outData.resize(static_cast<size_t>(length));
        const AZ::u64 read = file.Read(length, outData.data());
        file.Close();

        if (read != length)
        {
            outError = (AZStd::string::format("'%s' ended early", file.Name())).c_str();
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

        // Before Jolt asks for it: Jolt loads DXC by bare name, which only searches
        // the executable's directory and the system paths - the engine's bin when
        // running an installed engine's editor, which is not where this gem's files
        // are. Loading it here by absolute path makes Jolt's relative lookup find it
        // already in the process.
        if (!PreloadDxCompiler(m_failureReason))
        {
            return false;
        }

        JPH::Ref<JPH::ComputeSystemDX12> computeSystem = new JPH::ComputeSystemDX12();
        // Before Initialize: ComputeSystem ships no default loader, and CreateComputeShader
        // is called the moment the hair shaders load.
        computeSystem->mShaderLoader = &JoltHairComputeSystem::LoadShader;

        JPH::ComputeSystemResult result;
        if (!computeSystem->Initialize(static_cast<ID3D12Device*>(nativeDevice), result) || result.HasError())
        {
            m_failureReason = AZStd::string::format(
                "Jolt could not start its DirectX 12 compute backend on Atom's device: %s",
                result.HasError() ? result.GetError().c_str() : "unknown error");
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

    bool JoltHairComputeSystem::CopyToRhiBuffer(
        JPH::ComputeBuffer* source, AZ::RPI::Buffer* destination, AZ::u64 byteCount,
        AZStd::string& outFailureReason)
    {
#if defined(AZ_PLATFORM_WINDOWS) && defined(JPH_USE_DX12)
        if (!IsReady() || source == nullptr || destination == nullptr || byteCount == 0)
        {
            outFailureReason = "the compute system is not ready";
            return false;
        }

        ID3D12Resource* sourceResource =
            static_cast<JPH::ComputeBufferDX12*>(source)->GetResourceGPU();
        if (sourceResource == nullptr)
        {
            outFailureReason = "the Jolt buffer has no GPU resource";
            return false;
        }

        AZ::RHI::Buffer* rhiBuffer = destination->GetRHIBuffer();
        auto deviceBuffer = rhiBuffer != nullptr ? rhiBuffer->GetDeviceBuffer(0) : nullptr;
        if (deviceBuffer == nullptr)
        {
            outFailureReason = "the Atom buffer has no device buffer";
            return false;
        }
        ID3D12Resource* destinationResource = AZ::DX12::GetBufferResource(*deviceBuffer);
        if (destinationResource == nullptr)
        {
            outFailureReason = "the Atom buffer exposed no native resource";
            return false;
        }
        // Atom pool buffers are suballocations of one big resource; the copy has to
        // land at this buffer's offset within it, not at zero.
        const AZ::u64 destinationOffset = AZ::DX12::GetBufferAllocationOffset(*deviceBuffer);

        auto* queue = static_cast<JPH::ComputeQueueDX12*>(m_computeQueue.GetPtr());
        ID3D12GraphicsCommandList* commandList = queue->Start();
        if (commandList == nullptr)
        {
            outFailureReason = "the compute queue could not start a command list";
            return false;
        }
        commandList->CopyBufferRegion(destinationResource, destinationOffset, sourceResource, 0, byteCount);
        queue->Execute();
        queue->Wait();
        return true;
#else
        AZ_UNUSED(source);
        AZ_UNUSED(destination);
        AZ_UNUSED(byteCount);
        outFailureReason = "built without Jolt's DirectX 12 compute backend";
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
