#pragma once

#include <AzCore/Math/Matrix4x4.h>
#include <AzCore/Math/Color.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/parallel/mutex.h>
#include <AzCore/std/smart_ptr/unique_ptr.h>

#include <Atom/RHI/DrawPacket.h>
#include <Atom/RHI/GeometryView.h>
#include <Atom/RHI/PipelineState.h>
#include <Atom/RPI.Public/Buffer/Buffer.h>
#include <Atom/RPI.Public/FeatureProcessor.h>
#include <Atom/RPI.Public/Shader/Shader.h>
#include <Atom/RPI.Public/Shader/ShaderResourceGroup.h>

namespace JoltHair
{
    //! Renders hair strands from the GPU buffer Jolt's solver fills, milestone two of
    //! the hair gem: the strand positions never visit the CPU.
    //!
    //! Each hair instance owns two structured buffers here - a static segment index
    //! buffer and a per-frame positions buffer the solver's output is copied into,
    //! GPU to GPU - and one draw packet: a linear draw of (segments * 6) vertices with
    //! no vertex streams at all. The vertex shader pulls geometry through SV_VertexID,
    //! which is what lets the draw feed on a buffer a physics library wrote.
    //!
    //! Draws go into the "auxgeom" draw list, so the pipeline's existing AuxGeom pass
    //! renders them with depth against the scene and no pass or pipeline of our own is
    //! needed. That is a deliberate milestone-two boundary: proper material
    //! integration means a pass, shadows and lighting, and none of it is required to
    //! keep the geometry on the GPU.
    class JoltHairFeatureProcessor final : public AZ::RPI::FeatureProcessor
    {
    public:
        AZ_CLASS_ALLOCATOR(JoltHairFeatureProcessor, AZ::SystemAllocator);
        AZ_RTTI(JoltHair::JoltHairFeatureProcessor, "{8F3D51C2-7A94-4E06-B1D8-2C5F9E4A7361}", AZ::RPI::FeatureProcessor);

        static void Reflect(AZ::ReflectContext* context);

        JoltHairFeatureProcessor() = default;
        ~JoltHairFeatureProcessor() override = default;

        // AZ::RPI::FeatureProcessor
        void Activate() override;
        void Deactivate() override;
        void Render(const RenderPacket& packet) override;

        //! Handle to one hair instance's render data. Plain index + generation would be
        //! overkill at this scale; entries are looked up by pointer identity under the
        //! same mutex that guards the list.
        struct HairRenderEntry;

        //! Creates the render data for one hair instance. The positions buffer is
        //! created here (positionCount float3 elements) and the caller copies the
        //! solver's output into it each frame; the segment pairs are uploaded once.
        //! Returns null when the shader failed to load, in which case the caller
        //! should fall back to debug drawing.
        HairRenderEntry* AcquireHair(
            const char* debugName,
            AZ::u32 positionCount,
            const AZStd::vector<AZ::u32>& segmentIndexPairs,
            const AZ::Color& color,
            float halfWidth);

        void ReleaseHair(HairRenderEntry* entry);

        //! The buffer the solver's render positions must land in, and the world
        //! transform to draw them with. SetHairToWorld also carries the world position
        //! used for draw sorting.
        AZ::RPI::Buffer* GetPositionsBuffer(HairRenderEntry* entry) const;
        void SetHairToWorld(HairRenderEntry* entry, const AZ::Matrix4x4& hairToWorld, const AZ::Vector3& worldPosition);

    private:
        //! Builds the pipeline state on the first Render with a parent scene, which is
        //! the earliest the scene can say what render target the auxgeom list draws to.
        bool EnsurePipelineState();

        //! Builds an entry's draw packet once its SRG and the pipeline state exist.
        void EnsureDrawPacket(HairRenderEntry& entry);

        AZ::Data::Instance<AZ::RPI::Shader> m_shader;
        AZ::RHI::DrawListTag m_drawListTag;
        const AZ::RHI::PipelineState* m_pipelineState = nullptr;
        bool m_pipelineStateFailedOnce = false;

        AZStd::mutex m_hairMutex;
        AZStd::vector<AZStd::unique_ptr<HairRenderEntry>> m_hairs;
    };
} // namespace JoltHair
