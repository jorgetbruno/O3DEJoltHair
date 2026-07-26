#include <Clients/JoltHairFeatureProcessor.h>

#include <AzCore/Debug/Trace.h>
#include <AzCore/Serialization/SerializeContext.h>

#include <Atom/RHI/DrawPacketBuilder.h>
#include <Atom/RHI/RHISystemInterface.h>
#include <Atom/RPI.Public/Buffer/BufferSystemInterface.h>
#include <Atom/RPI.Public/RPIUtils.h>
#include <Atom/RPI.Public/Scene.h>
#include <Atom/RPI.Public/View.h>
#include <Atom/RPI.Reflect/Shader/ShaderAsset.h>

namespace JoltHair
{
    namespace
    {
        //! Product path of the gem's strand shader in the asset cache.
        constexpr const char* StrandShaderPath = "shaders/jolthairstrands.azshader";
    }

    //! Everything one hair instance needs to be drawn. The GeometryView lives here
    //! because the draw packet holds a pointer to it for its whole life.
    struct JoltHairFeatureProcessor::HairRenderEntry
    {
        HairRenderEntry()
            : m_geometryView(AZ::RHI::MultiDevice::AllDevices)
        {
        }

        AZ::RHI::GeometryView m_geometryView;
        AZ::Data::Instance<AZ::RPI::Buffer> m_positions;
        AZ::Data::Instance<AZ::RPI::Buffer> m_segments;
        AZ::Data::Instance<AZ::RPI::ShaderResourceGroup> m_srg;
        AZ::RHI::ConstPtr<AZ::RHI::DrawPacket> m_drawPacket;
        AZ::Matrix4x4 m_hairToWorld = AZ::Matrix4x4::CreateIdentity();
        AZ::Vector3 m_worldPosition = AZ::Vector3::CreateZero();
        AZ::u32 m_vertexCount = 0;
        bool m_transformDirty = true;
    };

    void JoltHairFeatureProcessor::Reflect(AZ::ReflectContext* context)
    {
        if (auto* serializeContext = azrtti_cast<AZ::SerializeContext*>(context))
        {
            if (serializeContext->FindClassData(azrtti_typeid<JoltHairFeatureProcessor>()) == nullptr)
            {
                serializeContext->Class<JoltHairFeatureProcessor, AZ::RPI::FeatureProcessor>()->Version(1);
            }
        }
    }

    void JoltHairFeatureProcessor::Activate()
    {
        // Not LoadCriticalShader: a missing shader must degrade to the debug-line
        // fallback, not stop the editor.
        m_shader = AZ::RPI::LoadShader(StrandShaderPath);
        AZ_Warning("JoltHair", m_shader != nullptr,
            "The strand shader '%s' did not load; hair will fall back to debug lines. Has the Asset Processor "
            "finished processing the JoltHair gem?", StrandShaderPath);

        if (m_shader)
        {
            m_drawListTag = m_shader->GetDrawListTag();
        }
    }

    void JoltHairFeatureProcessor::Deactivate()
    {
        AZStd::lock_guard<AZStd::mutex> lock(m_hairMutex);
        m_hairs.clear();
        m_pipelineState = nullptr;
        m_shader = nullptr;
    }

    bool JoltHairFeatureProcessor::EnsurePipelineState()
    {
        if (m_pipelineState != nullptr)
        {
            return true;
        }
        if (m_shader == nullptr || m_pipelineStateFailedOnce || GetParentScene() == nullptr)
        {
            return false;
        }

        AZ::RHI::PipelineStateDescriptorForDraw descriptor;
        m_shader->GetVariant(AZ::RPI::RootShaderVariantStableId).ConfigurePipelineState(descriptor);

        // No vertex streams at all: the vertex shader pulls its geometry from
        // structured buffers by SV_VertexID.
        descriptor.m_inputStreamLayout.SetTopology(AZ::RHI::PrimitiveTopology::TriangleList);
        descriptor.m_inputStreamLayout.Finalize();

        // The scene knows the attachments (and MSAA state) of whatever pass consumes
        // the auxgeom draw list; without this the PSO would be built against a
        // guessed render target and fail validation.
        if (!GetParentScene()->ConfigurePipelineState(m_drawListTag, descriptor))
        {
            AZ_Warning("JoltHair", false,
                "No pass in this render pipeline consumes the 'auxgeom' draw list, so hair ribbons have nowhere "
                "to draw. Falling back to debug lines.");
            m_pipelineStateFailedOnce = true;
            return false;
        }

        m_pipelineState = m_shader->AcquirePipelineState(descriptor);
        if (m_pipelineState == nullptr)
        {
            AZ_Warning("JoltHair", false, "The hair strand pipeline state failed to build.");
            m_pipelineStateFailedOnce = true;
            return false;
        }
        return true;
    }

    JoltHairFeatureProcessor::HairRenderEntry* JoltHairFeatureProcessor::AcquireHair(
        const char* debugName,
        AZ::u32 positionCount,
        const AZStd::vector<AZ::u32>& segmentIndexPairs,
        const AZ::Color& color,
        float halfWidth)
    {
        if (m_shader == nullptr || positionCount == 0 || segmentIndexPairs.size() < 2)
        {
            return nullptr;
        }

        auto entry = AZStd::make_unique<HairRenderEntry>();
        entry->m_vertexCount = RibbonVertexCount(segmentIndexPairs.size());

        auto* bufferSystem = AZ::RPI::BufferSystemInterface::Get();
        if (bufferSystem == nullptr)
        {
            return nullptr;
        }

        // The positions buffer is the hand-off point from the physics GPU work: the
        // solver's output is copied into it on-device each frame, and the vertex
        // shader reads it. ReadOnly means "the GPU pipeline reads it"; who writes it
        // (our copy) is outside Atom's view, which is exactly the interop being done.
        AZ::RPI::CommonBufferDescriptor positionsDescriptor;
        positionsDescriptor.m_bufferName = AZStd::string::format("JoltHair_%s_positions_%p", debugName, entry.get());
        positionsDescriptor.m_poolType = AZ::RPI::CommonBufferPoolType::ReadOnly;
        positionsDescriptor.m_elementSize = sizeof(float) * 3;
        positionsDescriptor.m_byteCount = static_cast<AZ::u64>(positionCount) * sizeof(float) * 3;
        entry->m_positions = bufferSystem->CreateBufferFromCommonPool(positionsDescriptor);

        AZ::RPI::CommonBufferDescriptor segmentsDescriptor;
        segmentsDescriptor.m_bufferName = AZStd::string::format("JoltHair_%s_segments_%p", debugName, entry.get());
        segmentsDescriptor.m_poolType = AZ::RPI::CommonBufferPoolType::ReadOnly;
        segmentsDescriptor.m_elementSize = sizeof(AZ::u32) * 2;
        segmentsDescriptor.m_byteCount = segmentIndexPairs.size() * sizeof(AZ::u32);
        segmentsDescriptor.m_bufferData = segmentIndexPairs.data();
        entry->m_segments = bufferSystem->CreateBufferFromCommonPool(segmentsDescriptor);

        if (entry->m_positions == nullptr || entry->m_segments == nullptr)
        {
            AZ_Warning("JoltHair", false, "Could not create the strand buffers for '%s'.", debugName);
            return nullptr;
        }

        entry->m_srg = AZ::RPI::ShaderResourceGroup::Create(m_shader->GetAsset(), AZ::Name("HairSrg"));
        if (entry->m_srg == nullptr)
        {
            AZ_Warning("JoltHair", false, "Could not create the strand SRG for '%s'.", debugName);
            return nullptr;
        }
        entry->m_srg->SetBufferView(
            entry->m_srg->FindShaderInputBufferIndex(AZ::Name("m_positions")), entry->m_positions->GetBufferView());
        entry->m_srg->SetBufferView(
            entry->m_srg->FindShaderInputBufferIndex(AZ::Name("m_segments")), entry->m_segments->GetBufferView());
        entry->m_srg->SetConstant(
            entry->m_srg->FindShaderInputConstantIndex(AZ::Name("m_color")), AZ::Vector4(color.GetR(), color.GetG(), color.GetB(), color.GetA()));
        entry->m_srg->SetConstant(entry->m_srg->FindShaderInputConstantIndex(AZ::Name("m_halfWidth")), halfWidth);

        HairRenderEntry* result = entry.get();
        {
            AZStd::lock_guard<AZStd::mutex> lock(m_hairMutex);
            m_hairs.push_back(AZStd::move(entry));
        }
        return result;
    }

    void JoltHairFeatureProcessor::ReleaseHair(HairRenderEntry* entry)
    {
        if (entry == nullptr)
        {
            return;
        }
        AZStd::lock_guard<AZStd::mutex> lock(m_hairMutex);
        for (auto it = m_hairs.begin(); it != m_hairs.end(); ++it)
        {
            if (it->get() == entry)
            {
                m_hairs.erase(it);
                return;
            }
        }
    }

    AZ::RPI::Buffer* JoltHairFeatureProcessor::GetPositionsBuffer(HairRenderEntry* entry) const
    {
        return entry != nullptr ? entry->m_positions.get() : nullptr;
    }

    void JoltHairFeatureProcessor::SetHairToWorld(
        HairRenderEntry* entry, const AZ::Matrix4x4& hairToWorld, const AZ::Vector3& worldPosition)
    {
        if (entry == nullptr)
        {
            return;
        }
        AZStd::lock_guard<AZStd::mutex> lock(m_hairMutex);
        entry->m_hairToWorld = hairToWorld;
        entry->m_worldPosition = worldPosition;
        entry->m_transformDirty = true;
    }

    void JoltHairFeatureProcessor::EnsureDrawPacket(HairRenderEntry& entry)
    {
        if (entry.m_drawPacket != nullptr || m_pipelineState == nullptr)
        {
            return;
        }

        entry.m_geometryView.Reset();
        entry.m_geometryView.SetDrawArguments(AZ::RHI::DrawArguments(AZ::RHI::DrawLinear(entry.m_vertexCount, 0)));

        AZ::RHI::DrawPacketBuilder builder(AZ::RHI::MultiDevice::AllDevices);
        builder.Begin(nullptr);
        builder.SetGeometryView(&entry.m_geometryView);

        AZ::RHI::DrawPacketBuilder::DrawRequest request;
        request.m_listTag = m_drawListTag;
        request.m_pipelineState = m_pipelineState;
        request.m_uniqueShaderResourceGroup = entry.m_srg->GetRHIShaderResourceGroup();
        builder.AddDrawItem(request);

        entry.m_drawPacket = builder.End();
    }

    void JoltHairFeatureProcessor::Render(const RenderPacket& packet)
    {
        if (!EnsurePipelineState())
        {
            return;
        }

        AZStd::lock_guard<AZStd::mutex> lock(m_hairMutex);
        for (auto& entry : m_hairs)
        {
            EnsureDrawPacket(*entry);
            if (entry->m_drawPacket == nullptr)
            {
                continue;
            }

            if (entry->m_transformDirty)
            {
                entry->m_srg->SetConstant(
                    entry->m_srg->FindShaderInputConstantIndex(AZ::Name("m_hairToWorld")), entry->m_hairToWorld);
                entry->m_transformDirty = false;
            }
            // Compile every frame: the transform changes whenever the hair moves, and
            // an unchanged compile is cheap next to everything else in the frame.
            entry->m_srg->Compile();

            for (const auto& view : packet.m_views)
            {
                if (view->HasDrawListTag(m_drawListTag))
                {
                    view->AddDrawPacket(entry->m_drawPacket.get(), entry->m_worldPosition);
                }
            }
        }
    }
} // namespace JoltHair
