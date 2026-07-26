#include <Editor/EditorJoltHairComponent.h>

#include <AzCore/Component/Entity.h>
#include <AzCore/Component/TransformBus.h>
#include <AzCore/Serialization/EditContext.h>
#include <AzCore/Serialization/SerializeContext.h>

#include <Clients/JoltHairComponent.h>

#include <Jolt/Physics/Hair/HairSettings.h>

namespace JoltHair
{
    void EditorJoltHairComponent::Reflect(AZ::ReflectContext* context)
    {
        JoltHairGroomSettings::Reflect(context);

        if (auto* serializeContext = azrtti_cast<AZ::SerializeContext*>(context))
        {
            serializeContext->Class<EditorJoltHairComponent, AzToolsFramework::Components::EditorComponentBase>()
                ->Version(1)
                ->Field("GroomSettings", &EditorJoltHairComponent::m_groomSettings)
                ->Field("DrawStrands", &EditorJoltHairComponent::m_drawStrands)
                ->Field("DebugColor", &EditorJoltHairComponent::m_debugColor)
                ->Field("TestSway", &EditorJoltHairComponent::m_testSway)
                ->Field("SwayAmplitude", &EditorJoltHairComponent::m_swayAmplitude)
                ->Field("SwayFrequency", &EditorJoltHairComponent::m_swayFrequency)
                ->Field("GpuRibbons", &EditorJoltHairComponent::m_gpuRibbons)
                ->Field("StrandWidth", &EditorJoltHairComponent::m_strandWidth)
                ;

            if (AZ::EditContext* editContext = serializeContext->GetEditContext())
            {
                editContext->Class<EditorJoltHairComponent>(
                    "Jolt Hair (experimental)",
                    "GPU strand simulation using Jolt's hair solver. The viewport shows the rest pose; "
                    "the hair only moves in game mode, and only with the DirectX 12 renderer.")
                    ->ClassElement(AZ::Edit::ClassElements::EditorData, "")
                        ->Attribute(AZ::Edit::Attributes::AppearsInAddComponentMenu, AZ_CRC_CE("Game"))
                        ->Attribute(AZ::Edit::Attributes::Category, "Jolt Physics")
                        ->Attribute(AZ::Edit::Attributes::AutoExpand, true)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_groomSettings,
                        "Groom", "The patch of hair to simulate.")
                        ->Attribute(AZ::Edit::Attributes::ChangeNotify, &EditorJoltHairComponent::OnGroomChanged)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_drawStrands,
                        "Draw strands", "Draw the strands, in the viewport and in game mode.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_debugColor,
                        "Debug colour", "Colour of the drawn strands.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_gpuRibbons,
                        "GPU ribbons", "Render strands as shaded ribbons straight from the GPU simulation "
                        "buffer. Off falls back to debug lines, which read the strands back every frame.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_strandWidth,
                        "Strand width", "Full width of each rendered strand ribbon.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.0005f)
                        ->Attribute(AZ::Edit::Attributes::Suffix, " m")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_testSway,
                        "Test sway", "Sway the scalp side to side in game mode, so the strands have "
                        "something to react to without wiring up input or animation.")
                        ->Attribute(AZ::Edit::Attributes::ChangeNotify, AZ::Edit::PropertyRefreshLevels::EntireTree)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_swayAmplitude,
                        "Sway amplitude", "How far the scalp travels to each side of rest.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.0f)
                        ->Attribute(AZ::Edit::Attributes::Suffix, " m")
                        ->Attribute(AZ::Edit::Attributes::Visibility, &EditorJoltHairComponent::GetSwayVisibility)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &EditorJoltHairComponent::m_swayFrequency,
                        "Sway frequency", "Full sways per second.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.0f)
                        ->Attribute(AZ::Edit::Attributes::Suffix, " Hz")
                        ->Attribute(AZ::Edit::Attributes::Visibility, &EditorJoltHairComponent::GetSwayVisibility)
                    ;
            }
        }
    }

    void EditorJoltHairComponent::GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided)
    {
        provided.push_back(AZ_CRC_CE("JoltHairService"));
    }

    void EditorJoltHairComponent::GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible)
    {
        incompatible.push_back(AZ_CRC_CE("JoltHairService"));
    }

    void EditorJoltHairComponent::GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required)
    {
        required.push_back(AZ_CRC_CE("TransformService"));
    }

    void EditorJoltHairComponent::Activate()
    {
        AzToolsFramework::Components::EditorComponentBase::Activate();
        AzFramework::EntityDebugDisplayEventBus::Handler::BusConnect(GetEntityId());
        AzToolsFramework::EditorComponentSelectionRequestsBus::Handler::BusConnect(GetEntityId());
        m_previewDirty = true;
    }

    void EditorJoltHairComponent::Deactivate()
    {
        AzToolsFramework::EditorComponentSelectionRequestsBus::Handler::BusDisconnect();
        AzFramework::EntityDebugDisplayEventBus::Handler::BusDisconnect();
        AzToolsFramework::Components::EditorComponentBase::Deactivate();
    }

    AZ::u32 EditorJoltHairComponent::OnGroomChanged()
    {
        m_previewDirty = true;
        return AZ::Edit::PropertyRefreshLevels::AttributesAndValues;
    }

    void EditorJoltHairComponent::RebuildPreview() const
    {
        m_previewLines.clear();
        m_previewBounds = AZ::Aabb::CreateNull();

        // Gravity only shapes the sagged rest pose Jolt precomputes; the preview shows
        // the modelled pose, so a nominal downward vector is enough to build with.
        float maxDistanceSq = 0.0f;
        JPH::Ref<JPH::HairSettings> hairSettings;
        if (m_groomSettings.m_source == JoltHairGroomSource::EntityRenderMesh)
        {
            AZStd::vector<AZ::Vector3> meshVertices;
            AZStd::vector<AZ::u32> meshIndices;
            if (!GatherEntityRenderGeometry(GetEntityId(), meshVertices, meshIndices))
            {
                // The mesh asset has not loaded yet. Stay dirty so the next viewport
                // frame tries again, but skip a few frames between attempts - building
                // a groom is not free and the asset can take a while.
                m_previewDirty = true;
                m_previewRetryCountdown = 30;
                return;
            }
            hairSettings = BuildGroomFromMesh(
                m_groomSettings, AZ::Vector3(0.0f, 0.0f, -9.81f), meshVertices, meshIndices, maxDistanceSq);
        }
        else
        {
            hairSettings = BuildProceduralGroom(m_groomSettings, AZ::Vector3(0.0f, 0.0f, -9.81f), maxDistanceSq);
        }
        if (hairSettings == nullptr)
        {
            return;
        }

        for (const JPH::HairSettings::RStrand& strand : hairSettings->mRenderStrands)
        {
            for (JPH::uint32 vertex = strand.mStartVtx; vertex + 1 < strand.mEndVtx; ++vertex)
            {
                const JPH::Float3& from = hairSettings->mRenderVertices[vertex].mPosition;
                const JPH::Float3& to = hairSettings->mRenderVertices[vertex + 1].mPosition;
                const AZ::Vector3 fromPoint(from.x, from.y, from.z);
                const AZ::Vector3 toPoint(to.x, to.y, to.z);
                m_previewLines.push_back(fromPoint);
                m_previewLines.push_back(toPoint);
                m_previewBounds.AddPoint(fromPoint);
                m_previewBounds.AddPoint(toPoint);
            }
        }
    }

    void EditorJoltHairComponent::DisplayEntityViewport(
        [[maybe_unused]] const AzFramework::ViewportInfo& viewportInfo,
        AzFramework::DebugDisplayRequests& debugDisplay)
    {
        if (!m_drawStrands)
        {
            return;
        }
        if (m_previewDirty && --m_previewRetryCountdown <= 0)
        {
            m_previewDirty = false;
            m_previewRetryCountdown = 0;
            RebuildPreview();
        }
        if (m_previewLines.empty())
        {
            return;
        }

        AZ::Transform worldTransform = AZ::Transform::CreateIdentity();
        AZ::TransformBus::EventResult(worldTransform, GetEntityId(), &AZ::TransformBus::Events::GetWorldTM);
        // Scale would stretch the groom without changing what the simulation builds from
        // it, since the groom is authored in metres.
        worldTransform.ExtractUniformScale();

        m_previewLinesWorld.resize(m_previewLines.size());
        for (size_t i = 0; i < m_previewLines.size(); ++i)
        {
            m_previewLinesWorld[i] = worldTransform.TransformPoint(m_previewLines[i]);
        }
        debugDisplay.DrawLines(m_previewLinesWorld, m_debugColor);
    }

    AZ::Aabb EditorJoltHairComponent::GetEditorSelectionBoundsViewport(
        [[maybe_unused]] const AzFramework::ViewportInfo& viewportInfo)
    {
        if (m_previewDirty && m_previewRetryCountdown <= 0)
        {
            m_previewDirty = false;
            RebuildPreview();
        }
        if (!m_previewBounds.IsValid())
        {
            return AZ::Aabb::CreateNull();
        }

        AZ::Transform worldTransform = AZ::Transform::CreateIdentity();
        AZ::TransformBus::EventResult(worldTransform, GetEntityId(), &AZ::TransformBus::Events::GetWorldTM);
        worldTransform.ExtractUniformScale();
        return m_previewBounds.GetTransformedAabb(worldTransform);
    }

    bool EditorJoltHairComponent::SupportsEditorRayIntersect()
    {
        return false;
    }

    AZ::Crc32 EditorJoltHairComponent::GetSwayVisibility() const
    {
        return m_testSway ? AZ::Edit::PropertyVisibility::Show : AZ::Edit::PropertyVisibility::Hide;
    }

    void EditorJoltHairComponent::BuildGameEntity(AZ::Entity* gameEntity)
    {
        if (auto* component = gameEntity->CreateComponent<JoltHairComponent>())
        {
            component->SetGroomSettings(m_groomSettings);
            component->SetDrawStrands(m_drawStrands);
            component->SetDebugColor(m_debugColor);
            component->SetTestSway(m_testSway, m_swayAmplitude, m_swayFrequency);
            component->SetRibbonRendering(m_gpuRibbons, m_strandWidth);
        }
    }
} // namespace JoltHair
