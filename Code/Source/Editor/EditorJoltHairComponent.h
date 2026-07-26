#pragma once

#include <AzCore/Math/Color.h>
#include <AzFramework/Entity/EntityDebugDisplayBus.h>
#include <AzToolsFramework/API/ComponentEntitySelectionBus.h>
#include <AzToolsFramework/ToolsComponents/EditorComponentBase.h>

#include <Clients/JoltHairGroomBuilder.h>

namespace JoltHair
{
    //! Editor Hair: previews the groom in the Edit viewport and spawns the runtime
    //! JoltHairComponent via BuildGameEntity, mirroring the JoltPhysics gem's
    //! editor/runtime split.
    //!
    //! The preview is the rest pose only - the strands as modelled, before anything has
    //! swung. That is all the editor can honestly show: simulating needs the GPU compute
    //! path, and running it against Atom's device while Atom is drawing the viewport is
    //! the frame-synchronisation problem this milestone deliberately has not solved. So
    //! what the hair actually *does* is only visible in game mode.
    //!
    //! The preview costs nothing, though: the groom is built on the CPU either way, and
    //! its rest-pose vertices are exactly what gets drawn.
    class EditorJoltHairComponent
        : public AzToolsFramework::Components::EditorComponentBase
        , private AzFramework::EntityDebugDisplayEventBus::Handler
        , private AzToolsFramework::EditorComponentSelectionRequestsBus::Handler
    {
    public:
        AZ_COMPONENT(EditorJoltHairComponent, "{B3F7A2D5-4E19-4C86-9A0B-5D2E8F1C7A34}",
            AzToolsFramework::Components::EditorComponentBase);

        static void Reflect(AZ::ReflectContext* context);

        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided);
        static void GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible);
        static void GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required);

        // EditorComponentBase
        void Activate() override;
        void Deactivate() override;
        void BuildGameEntity(AZ::Entity* gameEntity) override;

    private:
        // AzFramework::EntityDebugDisplayEvents
        void DisplayEntityViewport(
            const AzFramework::ViewportInfo& viewportInfo, AzFramework::DebugDisplayRequests& debugDisplay) override;

        // AzToolsFramework::EditorComponentSelectionRequestsBus - hair has no collider to
        // be picked against, so without this the entity could not be clicked in the
        // viewport at all.
        AZ::Aabb GetEditorSelectionBoundsViewport(const AzFramework::ViewportInfo& viewportInfo) override;
        bool SupportsEditorRayIntersect() override;

        //! Rebuilds the cached rest pose. The groom only changes when its settings do,
        //! and rebuilding it means re-running Jolt's strand initialisation, so it is not
        //! done per frame.
        void RebuildPreview() const;
        AZ::u32 OnGroomChanged();

        //! Edit-context helper: sway amplitude/frequency only show when sway is on.
        AZ::Crc32 GetSwayVisibility() const;

        JoltHairGroomSettings m_groomSettings;
        AZ::Color m_debugColor = AZ::Color(0.9f, 0.75f, 0.35f, 1.0f);
        bool m_drawStrands = true;
        bool m_testSway = false;
        float m_swayAmplitude = 0.4f;
        float m_swayFrequency = 0.5f;
        bool m_gpuRibbons = true;
        float m_strandWidth = 0.004f;

        //! Rest-pose strands in entity-local space, as point pairs ready to draw.
        mutable AZStd::vector<AZ::Vector3> m_previewLines;
        mutable AZStd::vector<AZ::Vector3> m_previewLinesWorld; //!< Per-frame scratch.
        mutable AZ::Aabb m_previewBounds = AZ::Aabb::CreateNull();
        mutable bool m_previewDirty = true;
        //! Frames to skip before retrying a preview whose mesh has not loaded yet.
        mutable int m_previewRetryCountdown = 0;
    };
} // namespace JoltHair
