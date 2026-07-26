#include <Clients/JoltHairComponent.h>

#include <AzCore/Component/Entity.h>
#include <AzCore/Debug/Trace.h>
#include <AzCore/Serialization/EditContext.h>
#include <AzCore/Serialization/SerializeContext.h>

#include <AzFramework/Entity/EntityDebugDisplayBus.h>
#include <AzFramework/Physics/PhysicsScene.h>
#include <AzFramework/Physics/PhysicsSystem.h>
#include <AzFramework/Physics/SystemBus.h>

#include <JoltPhysics/JoltPhysicsBus.h>

#include <Atom/RPI.Public/FeatureProcessorFactory.h>
#include <Atom/RPI.Public/Scene.h>

#include <Clients/JoltHairSegments.h>

#include <Jolt/Physics/Hair/Hair.h>
#include <Jolt/Physics/PhysicsSystem.h>

namespace JoltHair
{
    namespace
    {
        //! Jolt's own object layer for moving bodies. Hair collides against the world
        //! rather than being collided with, so it only needs a layer to test against.
        constexpr AZ::u32 DefaultCollisionLayerIndex = 0;
    }

    JoltHairComputeSystem& JoltHairComponent::GetSharedComputeSystem()
    {
        static JoltHairComputeSystem computeSystem;
        return computeSystem;
    }

    void JoltHairComponent::ShutdownSharedComputeSystem()
    {
        GetSharedComputeSystem().Shutdown();
    }

    JoltHairComponent::JoltHairComponent() = default;

    JoltHairComponent::~JoltHairComponent()
    {
        DestroyHair();
    }

    void JoltHairComponent::Reflect(AZ::ReflectContext* context)
    {
        JoltHairGroomSettings::Reflect(context);

        if (auto* serializeContext = azrtti_cast<AZ::SerializeContext*>(context))
        {
            serializeContext->Class<JoltHairComponent, AZ::Component>()
                ->Version(1)
                ->Field("GroomSettings", &JoltHairComponent::m_groomSettings)
                ->Field("DrawStrands", &JoltHairComponent::m_drawStrands)
                ->Field("DebugColor", &JoltHairComponent::m_debugColor)
                ->Field("TestSway", &JoltHairComponent::m_testSway)
                ->Field("SwayAmplitude", &JoltHairComponent::m_swayAmplitude)
                ->Field("SwayFrequency", &JoltHairComponent::m_swayFrequency)
                ->Field("GpuRibbons", &JoltHairComponent::m_gpuRibbons)
                ->Field("StrandWidth", &JoltHairComponent::m_strandWidth)
                ;

            JoltHairFeatureProcessor::Reflect(context);

            if (AZ::EditContext* editContext = serializeContext->GetEditContext())
            {
                editContext->Class<JoltHairComponent>(
                    "Jolt Hair (experimental)",
                    "GPU strand simulation using Jolt's hair solver. Requires the DirectX 12 renderer; "
                    "strands are drawn as debug lines, which reads them back from the GPU every frame.")
                    ->ClassElement(AZ::Edit::ClassElements::EditorData, "")
                        ->Attribute(AZ::Edit::Attributes::AppearsInAddComponentMenu, AZ_CRC_CE("Game"))
                        ->Attribute(AZ::Edit::Attributes::Category, "Jolt Physics")
                        ->Attribute(AZ::Edit::Attributes::AutoExpand, true)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairComponent::m_groomSettings,
                        "Groom", "The patch of hair to simulate.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairComponent::m_drawStrands,
                        "Draw strands", "Draw the simulated strands as debug lines.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairComponent::m_debugColor,
                        "Debug colour", "Colour of the debug strands.")
                    ;
            }
        }
    }

    void JoltHairComponent::GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided)
    {
        provided.push_back(AZ_CRC_CE("JoltHairService"));
    }

    void JoltHairComponent::GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible)
    {
        incompatible.push_back(AZ_CRC_CE("JoltHairService"));
    }

    void JoltHairComponent::GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required)
    {
        required.push_back(AZ_CRC_CE("TransformService"));
    }

    void JoltHairComponent::Activate()
    {
        AZ::TickBus::Handler::BusConnect();
    }

    void JoltHairComponent::Deactivate()
    {
        AZ::TickBus::Handler::BusDisconnect();
        ReleaseRenderEntry();
        DestroyHair();
        m_creationGaveUp = false;
        m_ribbonsGaveUp = false;
        m_ribbonSetupTicksRemaining = 600;
        m_meshWaitTicksRemaining = 600;
    }

    int JoltHairComponent::GetTickOrder()
    {
        // After physics: the hair collides against the bodies as they ended the frame,
        // and follows a head that has already moved.
        return AZ::TICK_PHYSICS + 1;
    }

    JPH::PhysicsSystem* JoltHairComponent::FindNativePhysicsSystem()
    {
        if (m_sceneHandle == AzPhysics::InvalidSceneHandle)
        {
            Physics::DefaultWorldBus::BroadcastResult(
                m_sceneHandle, &Physics::DefaultWorldRequests::GetDefaultSceneHandle);
        }
        if (m_sceneHandle == AzPhysics::InvalidSceneHandle)
        {
            return nullptr;
        }

        // Through the physics gem's bus rather than by casting a scene pointer: the bus
        // hands back null when the scene belongs to a different backend, so this gem
        // does no harm in a project not running Jolt.
        JPH::PhysicsSystem* physicsSystem = nullptr;
        JoltPhysics::JoltPhysicsSystemRequestBus::BroadcastResult(
            physicsSystem, &JoltPhysics::JoltPhysicsSystemRequests::GetNativePhysicsSystem, m_sceneHandle);
        return physicsSystem;
    }

    JoltHairComponent::CreateResult JoltHairComponent::CreateHair()
    {
        JoltHairComputeSystem& computeSystem = GetSharedComputeSystem();
        if (!computeSystem.Init())
        {
            AZ_Warning("JoltHair", false,
                "Hair on entity '%s' is inactive: %s.",
                GetEntity() ? GetEntity()->GetName().c_str() : "<unknown>", computeSystem.GetFailureReason().c_str());
            return CreateResult::Unusable;
        }

        JPH::PhysicsSystem* physicsSystem = FindNativePhysicsSystem();
        if (physicsSystem == nullptr)
        {
            // No warning: the scene may simply not exist yet.
            return CreateResult::NotReadyYet;
        }

        AZ::Transform worldTransform = AZ::Transform::CreateIdentity();
        AZ::TransformBus::EventResult(worldTransform, GetEntityId(), &AZ::TransformBus::Events::GetWorldTM);

        // Gravity is handed over in the hair's own space so Jolt can precompute the
        // sagged rest pose the strands are driven towards.
        const JPH::Vec3 worldGravity = physicsSystem->GetGravity();
        const AZ::Vector3 localGravity = worldTransform.GetRotation().GetInverseFull().TransformVector(
            AZ::Vector3(worldGravity.GetX(), worldGravity.GetY(), worldGravity.GetZ()));

        float maxDistanceSq = 0.0f;
        if (m_groomSettings.m_source == JoltHairGroomSource::EntityRenderMesh)
        {
            AZStd::vector<AZ::Vector3> meshVertices;
            AZStd::vector<AZ::u32> meshIndices;
            if (!GatherEntityRenderGeometry(GetEntityId(), meshVertices, meshIndices))
            {
                // The mesh asset loads asynchronously; not having geometry yet is the
                // normal first answer. An entity with no mesh at all stops retrying
                // eventually, with a reason.
                if (--m_meshWaitTicksRemaining < 0)
                {
                    AZ_Warning("JoltHair", false,
                        "Hair on entity '%s' is set to grow from the render mesh, but no render geometry ever "
                        "appeared. Does the entity have a Mesh component?",
                        GetEntity() ? GetEntity()->GetName().c_str() : "<unknown>");
                    return CreateResult::Unusable;
                }
                return CreateResult::NotReadyYet;
            }
            m_hairSettings = BuildGroomFromMesh(m_groomSettings, localGravity, meshVertices, meshIndices, maxDistanceSq);
        }
        else
        {
            m_hairSettings = BuildProceduralGroom(m_groomSettings, localGravity, maxDistanceSq);
        }
        if (m_hairSettings == nullptr)
        {
            // The builder has already said what was wrong with the settings.
            return CreateResult::Unusable;
        }
        m_hairSettings->InitCompute(computeSystem.GetComputeSystem());

        const AZ::Vector3 position = worldTransform.GetTranslation();
        const AZ::Quaternion rotation = worldTransform.GetRotation();
        m_hair = AZStd::make_unique<JPH::Hair>(
            m_hairSettings,
            JPH::RVec3(position.GetX(), position.GetY(), position.GetZ()),
            JPH::Quat(rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()),
            static_cast<JPH::ObjectLayer>(DefaultCollisionLayerIndex));
        m_hair->Init(computeSystem.GetComputeSystem());
        return CreateResult::Created;
    }

    void JoltHairComponent::DestroyHair()
    {
        ReleaseRenderEntry();
        m_hair.reset();
        m_hairSettings = nullptr;
        m_sceneHandle = AzPhysics::InvalidSceneHandle;
    }

    bool JoltHairComponent::TryCreateRenderEntry()
    {
        if (m_renderEntry != nullptr)
        {
            return true;
        }
        if (m_ribbonsGaveUp || m_hairSettings == nullptr)
        {
            return false;
        }
        if (--m_ribbonSetupTicksRemaining < 0)
        {
            AZ_Warning("JoltHair", false,
                "Hair on entity '%s' gave up waiting for ribbon rendering (no RPI scene, or the strand shader "
                "never appeared - is the Asset Processor done?). Falling back to debug lines.",
                GetEntity() ? GetEntity()->GetName().c_str() : "<unknown>");
            m_ribbonsGaveUp = true;
            return false;
        }

        AZ::RPI::Scene* scene = AZ::RPI::Scene::GetSceneForEntityId(GetEntityId());
        if (scene == nullptr)
        {
            return false; // retried next tick
        }

        // Registration with the factory is process-wide and idempotent-by-guard; the
        // gem has no system component, so the first hair does it.
        static bool s_factoryRegistered = false;
        if (!s_factoryRegistered)
        {
            if (auto* factory = AZ::RPI::FeatureProcessorFactory::Get())
            {
                factory->RegisterFeatureProcessor<JoltHairFeatureProcessor>();
                s_factoryRegistered = true;
            }
            else
            {
                return false;
            }
        }

        m_featureProcessor = scene->GetFeatureProcessor<JoltHairFeatureProcessor>();
        if (m_featureProcessor == nullptr)
        {
            m_featureProcessor = scene->EnableFeatureProcessor<JoltHairFeatureProcessor>();
        }
        if (m_featureProcessor == nullptr)
        {
            return false;
        }

        const AZStd::vector<AZ::u32> segmentPairs = BuildSegmentIndexPairs(*m_hairSettings);
        m_renderEntry = m_featureProcessor->AcquireHair(
            GetEntity() ? GetEntity()->GetName().c_str() : "hair",
            static_cast<AZ::u32>(m_hairSettings->mRenderVertices.size()),
            segmentPairs, m_debugColor, 0.5f * m_strandWidth);
        if (m_renderEntry != nullptr)
        {
            AZ_Printf("JoltHair", "Hair on entity '%s' rendering %zu segments as GPU ribbons.\n",
                GetEntity() ? GetEntity()->GetName().c_str() : "<unknown>", segmentPairs.size() / 2);
        }
        return m_renderEntry != nullptr;
    }

    void JoltHairComponent::ReleaseRenderEntry()
    {
        if (m_featureProcessor != nullptr && m_renderEntry != nullptr)
        {
            m_featureProcessor->ReleaseHair(m_renderEntry);
        }
        m_renderEntry = nullptr;
        m_featureProcessor = nullptr;
    }

    void JoltHairComponent::UpdateRenderEntry(const AZ::Vector3& hairPosition, const AZ::Quaternion& hairRotation)
    {
        AZ::RPI::Buffer* positionsBuffer = m_featureProcessor->GetPositionsBuffer(m_renderEntry);
        const AZ::u64 byteCount = static_cast<AZ::u64>(m_hairSettings->mRenderVertices.size()) * sizeof(float) * 3;

        AZStd::string copyFailure;
        if (!GetSharedComputeSystem().CopyToRhiBuffer(
                m_hair->GetRenderPositionsCB(), positionsBuffer, byteCount, copyFailure))
        {
            AZ_Warning("JoltHair", false,
                "Hair on entity '%s' could not copy strand positions to the renderer (%s); falling back to "
                "debug lines.",
                GetEntity() ? GetEntity()->GetName().c_str() : "<unknown>", copyFailure.c_str());
            ReleaseRenderEntry();
            m_ribbonsGaveUp = true;
            return;
        }

        m_featureProcessor->SetHairToWorld(
            m_renderEntry,
            AZ::Matrix4x4::CreateFromQuaternionAndTranslation(hairRotation, hairPosition),
            hairPosition);
    }

    void JoltHairComponent::OnTick(float deltaTime, [[maybe_unused]] AZ::ScriptTimePoint time)
    {
        if (m_hair == nullptr)
        {
            if (m_creationGaveUp)
            {
                return;
            }
            const CreateResult result = CreateHair();
            if (result != CreateResult::Created)
            {
                // Only a permanent failure stops the retries; waiting for the physics
                // scene is normal on the first few ticks.
                m_creationGaveUp = (result == CreateResult::Unusable);
                return;
            }
        }

        JPH::PhysicsSystem* physicsSystem = FindNativePhysicsSystem();
        if (physicsSystem == nullptr)
        {
            return;
        }

        AZ::Transform worldTransform = AZ::Transform::CreateIdentity();
        AZ::TransformBus::EventResult(worldTransform, GetEntityId(), &AZ::TransformBus::Events::GetWorldTM);
        AZ::Vector3 position = worldTransform.GetTranslation();
        const AZ::Quaternion rotation = worldTransform.GetRotation();

        if (m_testSway)
        {
            // Offset the scalp, not the entity: mutating the entity transform from its
            // own component would fight anything else that owns it. Jolt handles a
            // continuously moving root - that is the normal case for hair on a head -
            // so this exercises exactly the path a walking character would.
            m_swayTime += deltaTime;
            const float phase = AZ::Constants::TwoPi * m_swayFrequency * m_swayTime;
            position += rotation.TransformVector(
                AZ::Vector3(m_swayAmplitude * sinf(phase), 0.0f, 0.0f));
        }

        m_hair->SetPosition(JPH::RVec3(position.GetX(), position.GetY(), position.GetZ()));
        m_hair->SetRotation(JPH::Quat(rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()));

        // The single scalp joint sits at the hair's own origin, so both the joint-to-hair
        // transform and the joint matrix are identity. A skinned character would pass its
        // head joint here instead.
        const JPH::Mat44 jointToHair = JPH::Mat44::sIdentity();
        const JPH::Mat44 jointMatrix = JPH::Mat44::sIdentity();

        JoltHairComputeSystem& computeSystem = GetSharedComputeSystem();
        m_hair->Update(
            deltaTime, jointToHair, &jointMatrix, *physicsSystem, computeSystem.GetHairShaders(),
            computeSystem.GetComputeSystem(), computeSystem.GetComputeQueue());

        // Milestone two: hand the strand positions straight to the renderer, GPU to
        // GPU. The debug-line readback runs only while ribbons are off or still
        // coming up, so the expensive path is also the temporary one.
        if (m_gpuRibbons && TryCreateRenderEntry())
        {
            UpdateRenderEntry(position, rotation);
        }
        else if (m_drawStrands)
        {
            DrawStrands();
        }
    }

    void JoltHairComponent::DrawStrands()
    {
        AzFramework::DebugDisplayRequestBus::BusPtr debugDisplayBus;
        AzFramework::DebugDisplayRequestBus::Bind(
            debugDisplayBus, AzFramework::g_defaultSceneEntityDebugDisplayId);
        auto* debugDisplay = AzFramework::DebugDisplayRequestBus::FindFirstHandler(debugDisplayBus);
        if (debugDisplay == nullptr)
        {
            return;
        }

        // Stalls until the GPU is done and copies every strand back. Only defensible
        // because this milestone has no renderer for the positions yet.
        JoltHairComputeSystem& computeSystem = GetSharedComputeSystem();
        m_hair->ReadBackGPUState(computeSystem.GetComputeQueue());
        m_hair->LockReadBackBuffers();

        const JPH::Float3* renderPositions = m_hair->GetRenderPositions();
        if (renderPositions != nullptr)
        {
            const JPH::RMat44 hairToWorld = m_hair->GetWorldTransform();
            debugDisplay->SetColor(m_debugColor);

            for (const JPH::HairSettings::RStrand& strand : m_hairSettings->mRenderStrands)
            {
                for (JPH::uint32 vertex = strand.mStartVtx; vertex + 1 < strand.mEndVtx; ++vertex)
                {
                    const JPH::Vec3 from = hairToWorld * JPH::Vec3(renderPositions[vertex]);
                    const JPH::Vec3 to = hairToWorld * JPH::Vec3(renderPositions[vertex + 1]);
                    debugDisplay->DrawLine(
                        AZ::Vector3(from.GetX(), from.GetY(), from.GetZ()),
                        AZ::Vector3(to.GetX(), to.GetY(), to.GetZ()));
                }
            }
        }

        m_hair->UnlockReadBackBuffers();
    }
} // namespace JoltHair
