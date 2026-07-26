#include <Clients/JoltHairGroomBuilder.h>

#include <Clients/JoltHairJoltRuntime.h>

#include <AzCore/Debug/Trace.h>
#include <AzCore/Serialization/EditContext.h>
#include <AzCore/Serialization/SerializeContext.h>

namespace JoltHair
{
    void JoltHairGroomSettings::Reflect(AZ::ReflectContext* context)
    {
        if (auto* serializeContext = azrtti_cast<AZ::SerializeContext*>(context))
        {
            serializeContext->Class<JoltHairGroomSettings>()
                ->Version(1)
                ->Field("ScalpSize", &JoltHairGroomSettings::m_scalpSize)
                ->Field("StrandsPerSide", &JoltHairGroomSettings::m_strandsPerSide)
                ->Field("VerticesPerStrand", &JoltHairGroomSettings::m_verticesPerStrand)
                ->Field("StrandLength", &JoltHairGroomSettings::m_strandLength)
                ->Field("HairRadius", &JoltHairGroomSettings::m_hairRadius)
                ->Field("SimulatedFraction", &JoltHairGroomSettings::m_simulatedFraction)
                ->Field("EnableCollision", &JoltHairGroomSettings::m_enableCollision)
                ->Field("LinearDamping", &JoltHairGroomSettings::m_linearDamping)
                ->Field("AngularDamping", &JoltHairGroomSettings::m_angularDamping)
                ;

            if (AZ::EditContext* editContext = serializeContext->GetEditContext())
            {
                editContext->Class<JoltHairGroomSettings>(
                    "Jolt Hair Groom", "A procedural patch of hair, in place of an authored groom asset.")
                    ->ClassElement(AZ::Edit::ClassElements::EditorData, "")
                        ->Attribute(AZ::Edit::Attributes::AutoExpand, true)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_scalpSize,
                        "Scalp size", "Size of the patch the strands grow from.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_strandsPerSide,
                        "Strands per side", "Strand count is the square of this.")
                        ->Attribute(AZ::Edit::Attributes::Min, 2)
                        ->Attribute(AZ::Edit::Attributes::Max, 64)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_verticesPerStrand,
                        "Vertices per strand", "More is smoother and slower.")
                        ->Attribute(AZ::Edit::Attributes::Min, 2)
                        ->Attribute(AZ::Edit::Attributes::Max, 32)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_strandLength,
                        "Strand length", "Length of each strand.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.01f)
                        ->Attribute(AZ::Edit::Attributes::Suffix, " m")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_hairRadius,
                        "Hair radius", "Radius used for collision against the world.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.0001f)
                        ->Attribute(AZ::Edit::Attributes::Suffix, " m")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_simulatedFraction,
                        "Simulated fraction", "Fraction of strands simulated; the rest follow their neighbours.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.01f)
                        ->Attribute(AZ::Edit::Attributes::Max, 1.0f)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_enableCollision,
                        "Enable collision", "Collide strands with the physics world.")
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_linearDamping,
                        "Linear damping", "Damping of strand motion.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.0f)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_angularDamping,
                        "Angular damping", "Damping of strand twisting.")
                        ->Attribute(AZ::Edit::Attributes::Min, 0.0f)
                    ;
            }
        }
    }

    JPH::Ref<JPH::HairSettings> BuildProceduralGroom(
        const JoltHairGroomSettings& settings, const AZ::Vector3& gravity, float& outMaxDistanceSqHairToScalp)
    {
        outMaxDistanceSqHairToScalp = 0.0f;

        // Self-sufficient on purpose: this runs from the runtime module and from the
        // editor module's viewport preview, and each has its own null-by-default Jolt
        // globals. Leaving it to the caller is what crashed game mode once already.
        JoltHairJoltRuntime::EnsureInstalled();

        if (settings.m_strandsPerSide < 2 || settings.m_verticesPerStrand < 2 ||
            settings.m_strandLength <= 0.0f || settings.m_scalpSize.GetX() <= 0.0f || settings.m_scalpSize.GetY() <= 0.0f)
        {
            AZ_Warning("JoltHair", false,
                "Groom settings do not describe a groom (needs at least 2 strands per side, 2 vertices per strand, "
                "a positive length and a scalp with area). No hair was built.");
            return nullptr;
        }

        JPH::Ref<JPH::HairSettings> hairSettings = new JPH::HairSettings();

        // The scalp: a single quad in the XY plane, hair growing down -Z. Two triangles
        // are the fewest that can carry barycentric attachment for the strand roots,
        // which is what Jolt skins the roots against.
        const float halfX = 0.5f * settings.m_scalpSize.GetX();
        const float halfY = 0.5f * settings.m_scalpSize.GetY();
        hairSettings->mScalpVertices = {
            JPH::Float3(-halfX, -halfY, 0.0f),
            JPH::Float3(halfX, -halfY, 0.0f),
            JPH::Float3(halfX, halfY, 0.0f),
            JPH::Float3(-halfX, halfY, 0.0f),
        };
        hairSettings->mScalpTriangles = {
            JPH::IndexedTriangleNoMaterial(0, 1, 2),
            JPH::IndexedTriangleNoMaterial(0, 2, 3),
        };

        // One joint, bound at the origin: the whole patch is rigid and follows whatever
        // transform the caller passes to Update. A real character would bind the scalp
        // to its head joints here.
        hairSettings->mScalpInverseBindPose = { JPH::Mat44::sIdentity() };
        hairSettings->mScalpNumSkinWeightsPerVertex = 1;
        hairSettings->mScalpSkinWeights.resize(hairSettings->mScalpVertices.size());
        for (JPH::HairSettings::SkinWeight& weight : hairSettings->mScalpSkinWeights)
        {
            weight.mJointIdx = 0;
            weight.mWeight = 1.0f;
        }

        // Strands on a regular grid across the patch, hanging straight down. The roots
        // sit exactly on the scalp plane so Jolt's root-to-scalp distance check passes.
        JPH::Array<JPH::HairSettings::SVertex> vertices;
        JPH::Array<JPH::HairSettings::SStrand> strands;
        const AZ::u32 strandsPerSide = settings.m_strandsPerSide;
        vertices.reserve(static_cast<size_t>(strandsPerSide) * strandsPerSide * settings.m_verticesPerStrand);

        const float segmentLength = settings.m_strandLength / static_cast<float>(settings.m_verticesPerStrand - 1);
        for (AZ::u32 iy = 0; iy < strandsPerSide; ++iy)
        {
            for (AZ::u32 ix = 0; ix < strandsPerSide; ++ix)
            {
                const float u = static_cast<float>(ix) / static_cast<float>(strandsPerSide - 1);
                const float v = static_cast<float>(iy) / static_cast<float>(strandsPerSide - 1);
                const float x = -halfX + u * settings.m_scalpSize.GetX();
                const float y = -halfY + v * settings.m_scalpSize.GetY();

                const JPH::uint32 firstVertex = static_cast<JPH::uint32>(vertices.size());
                for (AZ::u32 iv = 0; iv < settings.m_verticesPerStrand; ++iv)
                {
                    // The root is pinned (inverse mass 0) so the strand hangs from the
                    // scalp instead of falling off it.
                    const float invMass = (iv == 0) ? 0.0f : 1.0f;
                    vertices.push_back(JPH::HairSettings::SVertex(
                        JPH::Float3(x, y, -segmentLength * static_cast<float>(iv)), invMass));
                }
                strands.push_back(
                    JPH::HairSettings::SStrand(firstVertex, static_cast<JPH::uint32>(vertices.size()), 0));
            }
        }

        JPH::HairSettings::Material material;
        material.mEnableCollision = settings.m_enableCollision;
        material.mLinearDamping = settings.m_linearDamping;
        material.mAngularDamping = settings.m_angularDamping;
        // A Gradient, since Jolt lets the radius taper along a strand; a procedural
        // groom is a constant, so both ends take the same value.
        material.mHairRadius = JPH::HairSettings::Gradient(settings.m_hairRadius, settings.m_hairRadius);
        material.mSimulationStrandsFraction = settings.m_simulatedFraction;
        hairSettings->mMaterials.push_back(material);

        // Gravity is given in the hair's own space so Jolt can precompute the sagged
        // rest pose; the caller passes the world gravity already rotated into it.
        hairSettings->mInitialGravity = JPH::Vec3(gravity.GetX(), gravity.GetY(), gravity.GetZ());
        hairSettings->mSimulationBoundsPadding = JPH::Vec3::sReplicate(0.1f);

        hairSettings->InitRenderAndSimulationStrands(vertices, strands);
        hairSettings->Init(outMaxDistanceSqHairToScalp);
        return hairSettings;
    }
} // namespace JoltHair
