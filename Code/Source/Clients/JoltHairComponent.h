#pragma once

#include <AzCore/Component/Component.h>
#include <AzCore/Component/TickBus.h>
#include <AzCore/Component/TransformBus.h>
#include <AzCore/Math/Color.h>
#include <AzCore/std/smart_ptr/unique_ptr.h>

#include <AzFramework/Physics/Common/PhysicsTypes.h>

#include <Clients/JoltHairComputeSystem.h>
#include <Clients/JoltHairGroomBuilder.h>
#include <Clients/JoltHairFeatureProcessor.h>

namespace JPH
{
    class Hair;
    class HairSettings;
    class PhysicsSystem;
} // namespace JPH

namespace JoltHair
{
    //! A patch of simulated hair attached to an entity.
    //!
    //! This is the first milestone of the hair gem, and it is deliberately narrow: it
    //! proves the parts that were unknown - handing Atom's D3D12 device to Jolt, running
    //! the hair compute shaders against the physics gem's scene, and getting strand
    //! positions back - and draws the result as debug lines.
    //!
    //! Drawing through the debug renderer means reading every strand back from the GPU
    //! each frame, which is the one thing GPU hair exists to avoid. That is the point of
    //! stopping here: the simulation can be judged before any of the Atom rendering work
    //! is written, and the readback is exactly what the next milestone deletes when the
    //! render positions buffer is bound into a pass instead.
    class JoltHairComponent
        : public AZ::Component
        , private AZ::TickBus::Handler
    {
    public:
        AZ_COMPONENT(JoltHairComponent, "{4A7D2E81-6B35-4C09-9F1A-8D5E2B7C3046}");

        static void Reflect(AZ::ReflectContext* context);
        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided);
        static void GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible);
        static void GetRequiredServices(AZ::ComponentDescriptor::DependencyArrayType& required);

        JoltHairComponent();
        ~JoltHairComponent() override;

        //! Configuration, set by the editor component when it spawns this one.
        void SetGroomSettings(const JoltHairGroomSettings& groomSettings)
        {
            m_groomSettings = groomSettings;
        }
        void SetDrawStrands(bool drawStrands)
        {
            m_drawStrands = drawStrands;
        }
        void SetDebugColor(const AZ::Color& debugColor)
        {
            m_debugColor = debugColor;
        }
        void SetTestSway(bool enabled, float amplitudeMeters, float frequencyHz)
        {
            m_testSway = enabled;
            m_swayAmplitude = amplitudeMeters;
            m_swayFrequency = frequencyHz;
        }
        void SetRibbonRendering(bool gpuRibbons, float strandWidth)
        {
            m_gpuRibbons = gpuRibbons;
            m_strandWidth = strandWidth;
        }

        //! The compute system every hair instance shares. Owned by the module rather
        //! than by any one component: bringing up a second one would mean a second set
        //! of compiled shaders and a second queue on the same device.
        static JoltHairComputeSystem& GetSharedComputeSystem();

        //! Releases the shared compute system's device resources. Called from the
        //! module destructors: the instance itself is a function-local static and so
        //! would otherwise be torn down during static destruction, after the AZ
        //! allocators and after Atom has taken its device away.
        static void ShutdownSharedComputeSystem();

    protected:
        // AZ::Component
        void Activate() override;
        void Deactivate() override;

        // AZ::TickBus
        void OnTick(float deltaTime, AZ::ScriptTimePoint time) override;
        int GetTickOrder() override;

    private:
        //! Why hair could not be created yet.
        enum class CreateResult
        {
            Created,
            //! Nothing is wrong; the physics scene simply does not exist yet. Retried.
            NotReadyYet,
            //! No DX12 device, or a groom that does not describe hair. Neither changes
            //! by trying again, so the component goes inert and says so once.
            Unusable,
        };

        //! Builds the groom and the native hair instance.
        CreateResult CreateHair();
        void DestroyHair();

        //! The physics gem's native system for this entity's scene, or null before the
        //! scene exists.
        JPH::PhysicsSystem* FindNativePhysicsSystem();

        //! Reads the simulated strands back and draws them. The fallback when ribbon
        //! rendering is off or unavailable - it stalls on a GPU readback every frame,
        //! which is what the ribbon path exists to avoid.
        void DrawStrands();

        //! Milestone two: draw from the GPU buffer through Atom. Registers this hair
        //! with the feature processor (creating it on the scene if needed) and returns
        //! true once the render entry exists. Retried per tick while the pieces it
        //! needs (RPI scene, processed shader) may still be appearing.
        bool TryCreateRenderEntry();
        void ReleaseRenderEntry();

        //! Pushes this frame's positions and transform to the renderer. On copy
        //! failure the entry is torn down and the component falls back to debug lines
        //! rather than drawing stale geometry forever.
        void UpdateRenderEntry(const AZ::Vector3& hairPosition, const AZ::Quaternion& hairRotation);

        JoltHairGroomSettings m_groomSettings;
        AZ::Color m_debugColor = AZ::Color(0.9f, 0.75f, 0.35f, 1.0f);
        bool m_drawStrands = true;

        //! Built-in test motion: sways the scalp side to side so the strands have
        //! something to react to. Game mode gives you no way to grab an entity - the
        //! editor gizmos are edit-mode only - so without this, seeing the hair do
        //! anything but hang means writing input or animation first.
        bool m_testSway = false;
        float m_swayAmplitude = 0.4f; //!< Metres of travel each side of rest.
        float m_swayFrequency = 0.5f; //!< Full sways per second.
        float m_swayTime = 0.0f;

        JPH::Ref<JPH::HairSettings> m_hairSettings;
        AZStd::unique_ptr<JPH::Hair> m_hair;
        AzPhysics::SceneHandle m_sceneHandle = AzPhysics::InvalidSceneHandle;

        //! Set when creation failed for a reason that will not change, so the failure
        //! is reported once instead of every tick.
        bool m_creationGaveUp = false;

        //! Milestone two rendering: ribbons drawn straight from the GPU buffer.
        bool m_gpuRibbons = true;
        float m_strandWidth = 0.004f; //!< Full ribbon width in metres.

        JoltHairFeatureProcessor* m_featureProcessor = nullptr;
        JoltHairFeatureProcessor::HairRenderEntry* m_renderEntry = nullptr;
        //! Ticks spent waiting for the entity's render mesh to load before giving up
        //! on a mesh-sourced groom. Mirrors the mesh collider's bake: the mesh asset
        //! loads asynchronously and "not yet" is the normal first answer.
        int m_meshWaitTicksRemaining = 600;

        //! Ticks spent waiting for the scene / shader before giving up on ribbons.
        //! The shader appears when the Asset Processor finishes the gem's assets,
        //! which on a first run can genuinely take this long.
        int m_ribbonSetupTicksRemaining = 600;
        bool m_ribbonsGaveUp = false;
    };
} // namespace JoltHair
