#include <Clients/JoltHairGroomBuilder.h>

#include <Clients/JoltHairJoltRuntime.h>

#include <AzCore/Component/TransformBus.h>
#include <AzCore/Debug/Trace.h>
#include <AzCore/Math/Aabb.h>
#include <AzCore/Serialization/EditContext.h>
#include <AzCore/Serialization/SerializeContext.h>
#include <AzCore/std/sort.h>

#include <AzFramework/Visibility/VisibleGeometryBus.h>

namespace JoltHair
{
    void JoltHairGroomSettings::Reflect(AZ::ReflectContext* context)
    {
        if (auto* serializeContext = azrtti_cast<AZ::SerializeContext*>(context))
        {
            serializeContext->Class<JoltHairGroomSettings>()
                ->Version(2)
                ->Field("Source", &JoltHairGroomSettings::m_source)
                ->Field("StrandCount", &JoltHairGroomSettings::m_strandCount)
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
                    ->DataElement(AZ::Edit::UIHandlers::ComboBox, &JoltHairGroomSettings::m_source,
                        "Source", "Where the strands grow from: a rectangular patch, or the entity's own "
                        "render mesh (fur on anything with a Mesh component).")
                        ->EnumAttribute(JoltHairGroomSource::ProceduralPatch, "Procedural patch")
                        ->EnumAttribute(JoltHairGroomSource::EntityRenderMesh, "Entity render mesh")
                        ->Attribute(AZ::Edit::Attributes::ChangeNotify, AZ::Edit::PropertyRefreshLevels::EntireTree)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_strandCount,
                        "Strand count", "Strands grown across the mesh surface, spread uniformly by area.")
                        ->Attribute(AZ::Edit::Attributes::Min, 1)
                        ->Attribute(AZ::Edit::Attributes::Max, 4096)
                        ->Attribute(AZ::Edit::Attributes::Visibility, &JoltHairGroomSettings::GetMeshVisibility)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_scalpSize,
                        "Scalp size", "Size of the patch the strands grow from.")
                        ->Attribute(AZ::Edit::Attributes::Visibility, &JoltHairGroomSettings::GetPatchVisibility)
                    ->DataElement(AZ::Edit::UIHandlers::Default, &JoltHairGroomSettings::m_strandsPerSide,
                        "Strands per side", "Strand count is the square of this.")
                        ->Attribute(AZ::Edit::Attributes::Min, 2)
                        ->Attribute(AZ::Edit::Attributes::Max, 64)
                        ->Attribute(AZ::Edit::Attributes::Visibility, &JoltHairGroomSettings::GetPatchVisibility)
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

    AZ::Crc32 JoltHairGroomSettings::GetPatchVisibility() const
    {
        return m_source == JoltHairGroomSource::ProceduralPatch ? AZ::Edit::PropertyVisibility::Show
                                                                : AZ::Edit::PropertyVisibility::Hide;
    }

    AZ::Crc32 JoltHairGroomSettings::GetMeshVisibility() const
    {
        return m_source == JoltHairGroomSource::EntityRenderMesh ? AZ::Edit::PropertyVisibility::Show
                                                                 : AZ::Edit::PropertyVisibility::Hide;
    }

    namespace
    {
        //! Shared tail of both groom builders: material, gravity, strand init.
        void FinishGroom(
            const JoltHairGroomSettings& settings,
            const AZ::Vector3& gravity,
            const JPH::Array<JPH::HairSettings::SVertex>& vertices,
            const JPH::Array<JPH::HairSettings::SStrand>& strands,
            JPH::HairSettings& hairSettings,
            float& outMaxDistanceSqHairToScalp)
        {
            JPH::HairSettings::Material material;
            material.mEnableCollision = settings.m_enableCollision;
            material.mLinearDamping = settings.m_linearDamping;
            material.mAngularDamping = settings.m_angularDamping;
            // A Gradient, since Jolt lets the radius taper along a strand; these grooms
            // use a constant, so both ends take the same value.
            material.mHairRadius = JPH::HairSettings::Gradient(settings.m_hairRadius, settings.m_hairRadius);
            material.mSimulationStrandsFraction = settings.m_simulatedFraction;
            hairSettings.mMaterials.push_back(material);

            // Gravity is given in the hair's own space so Jolt can precompute the sagged
            // rest pose; the caller passes the world gravity already rotated into it.
            hairSettings.mInitialGravity = JPH::Vec3(gravity.GetX(), gravity.GetY(), gravity.GetZ());
            hairSettings.mSimulationBoundsPadding = JPH::Vec3::sReplicate(0.1f);

            hairSettings.InitRenderAndSimulationStrands(vertices, strands);
            hairSettings.Init(outMaxDistanceSqHairToScalp);
        }

        //! Deterministic generator for strand placement: the same mesh and count must
        //! give the same groom on every run, or a level would grow different fur each
        //! time it loads.
        struct DeterministicRandom
        {
            AZ::u64 m_state = 0x853C49E6748FEA9Bull;

            float NextUnitFloat()
            {
                m_state = m_state * 6364136223846793005ull + 1442695040888963407ull;
                return static_cast<float>((m_state >> 33) & 0xFFFFFF) / static_cast<float>(0x1000000);
            }
        };
    }

    JPH::Ref<JPH::HairSettings> BuildGroomFromMesh(
        const JoltHairGroomSettings& settings,
        const AZ::Vector3& gravity,
        const AZStd::vector<AZ::Vector3>& vertices,
        const AZStd::vector<AZ::u32>& indices,
        float& outMaxDistanceSqHairToScalp)
    {
        outMaxDistanceSqHairToScalp = 0.0f;
        JoltHairJoltRuntime::EnsureInstalled();

        if (settings.m_strandCount == 0 || settings.m_verticesPerStrand < 2 || settings.m_strandLength <= 0.0f ||
            vertices.size() < 3 || indices.size() < 3 || indices.size() % 3 != 0)
        {
            AZ_Warning("JoltHair", false,
                "Mesh groom settings do not describe a groom (needs strands, at least 2 vertices per strand, a "
                "positive length and a triangle mesh). No hair was built.");
            return nullptr;
        }

        // Triangles usable for growth, with their areas for uniform sampling.
        // Degenerate triangles carry no area and no normal, so they are skipped
        // entirely rather than growing zero-length hair somewhere arbitrary.
        struct GrowthTriangle
        {
            AZ::u32 m_i0, m_i1, m_i2;
            AZ::Vector3 m_normal;
            float m_cumulativeArea;
        };
        AZStd::vector<GrowthTriangle> triangles;
        triangles.reserve(indices.size() / 3);
        float totalArea = 0.0f;
        for (size_t t = 0; t + 2 < indices.size(); t += 3)
        {
            const AZ::u32 i0 = indices[t + 0];
            const AZ::u32 i1 = indices[t + 1];
            const AZ::u32 i2 = indices[t + 2];
            if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
            {
                continue;
            }
            const AZ::Vector3 crossProduct =
                (vertices[i1] - vertices[i0]).Cross(vertices[i2] - vertices[i0]);
            const float doubleArea = crossProduct.GetLength();
            if (doubleArea < 1e-12f)
            {
                continue;
            }
            totalArea += 0.5f * doubleArea;
            triangles.push_back({ i0, i1, i2, crossProduct / doubleArea, totalArea });
        }
        if (triangles.empty() || totalArea <= 0.0f)
        {
            AZ_Warning("JoltHair", false, "The mesh has no surface area to grow hair from.");
            return nullptr;
        }

        JPH::Ref<JPH::HairSettings> hairSettings = new JPH::HairSettings();

        // The mesh itself is the scalp: roots are skinned to real surface triangles,
        // which is exactly what an authored character groom does.
        hairSettings->mScalpVertices.reserve(vertices.size());
        for (const AZ::Vector3& vertex : vertices)
        {
            hairSettings->mScalpVertices.push_back(JPH::Float3(vertex.GetX(), vertex.GetY(), vertex.GetZ()));
        }
        hairSettings->mScalpTriangles.reserve(indices.size() / 3);
        for (size_t t = 0; t + 2 < indices.size(); t += 3)
        {
            hairSettings->mScalpTriangles.push_back(
                JPH::IndexedTriangleNoMaterial(indices[t + 0], indices[t + 1], indices[t + 2]));
        }
        hairSettings->mScalpInverseBindPose = { JPH::Mat44::sIdentity() };
        hairSettings->mScalpNumSkinWeightsPerVertex = 1;
        hairSettings->mScalpSkinWeights.resize(hairSettings->mScalpVertices.size());
        for (JPH::HairSettings::SkinWeight& weight : hairSettings->mScalpSkinWeights)
        {
            weight.mJointIdx = 0;
            weight.mWeight = 1.0f;
        }

        // Roots sampled uniformly by area; each strand grows straight out along its
        // triangle's face normal and the solver's gravity preload sags it from there.
        JPH::Array<JPH::HairSettings::SVertex> strandVertices;
        JPH::Array<JPH::HairSettings::SStrand> strands;
        strandVertices.reserve(static_cast<size_t>(settings.m_strandCount) * settings.m_verticesPerStrand);
        const float segmentLength = settings.m_strandLength / static_cast<float>(settings.m_verticesPerStrand - 1);

        DeterministicRandom random;
        for (AZ::u32 strandIndex = 0; strandIndex < settings.m_strandCount; ++strandIndex)
        {
            const float areaTarget = random.NextUnitFloat() * totalArea;
            auto it = AZStd::lower_bound(
                triangles.begin(), triangles.end(), areaTarget,
                [](const GrowthTriangle& triangle, float value)
                {
                    return triangle.m_cumulativeArea < value;
                });
            const GrowthTriangle& triangle = it != triangles.end() ? *it : triangles.back();

            // Uniform barycentric point via the square-root trick.
            const float r1 = sqrtf(random.NextUnitFloat());
            const float r2 = random.NextUnitFloat();
            const AZ::Vector3 root = vertices[triangle.m_i0] * (1.0f - r1) +
                vertices[triangle.m_i1] * (r1 * (1.0f - r2)) + vertices[triangle.m_i2] * (r1 * r2);

            const JPH::uint32 firstVertex = static_cast<JPH::uint32>(strandVertices.size());
            for (AZ::u32 v = 0; v < settings.m_verticesPerStrand; ++v)
            {
                const AZ::Vector3 position = root + triangle.m_normal * (segmentLength * static_cast<float>(v));
                const float invMass = (v == 0) ? 0.0f : 1.0f;
                strandVertices.push_back(JPH::HairSettings::SVertex(
                    JPH::Float3(position.GetX(), position.GetY(), position.GetZ()), invMass));
            }
            strands.push_back(
                JPH::HairSettings::SStrand(firstVertex, static_cast<JPH::uint32>(strandVertices.size()), 0));
        }

        FinishGroom(settings, gravity, strandVertices, strands, *hairSettings, outMaxDistanceSqHairToScalp);
        return hairSettings;
    }

    bool GatherEntityRenderGeometry(
        const AZ::EntityId& entityId, AZStd::vector<AZ::Vector3>& outVertices, AZStd::vector<AZ::u32>& outIndices)
    {
        outVertices.clear();
        outIndices.clear();

        AzFramework::VisibleGeometryContainer geometryContainer;
        AzFramework::VisibleGeometryRequestBus::Event(
            entityId, &AzFramework::VisibleGeometryRequests::BuildVisibleGeometry,
            AZ::Aabb::CreateNull(), geometryContainer);

        AZ::Transform entityWorldTransform = AZ::Transform::CreateIdentity();
        AZ::TransformBus::EventResult(entityWorldTransform, entityId, &AZ::TransformBus::Events::GetWorldTM);
        const AZ::Transform worldToEntity = entityWorldTransform.GetInverse();

        // Same merge the physics gem's mesh collider does: each geometry entry carries
        // its own local-to-world, and everything lands in entity-local space so the
        // groom follows the entity's transform.
        for (const AzFramework::VisibleGeometry& geometry : geometryContainer)
        {
            if (geometry.m_vertices.size() < 9 || geometry.m_vertices.size() % 3 != 0 ||
                geometry.m_indices.size() < 3 || geometry.m_indices.size() % 3 != 0)
            {
                continue;
            }
            const AZ::u32 baseVertex = static_cast<AZ::u32>(outVertices.size());
            const size_t vertexCount = geometry.m_vertices.size() / 3;
            outVertices.reserve(outVertices.size() + vertexCount);
            for (size_t i = 0; i < vertexCount; ++i)
            {
                const AZ::Vector3 localVertex(
                    geometry.m_vertices[i * 3 + 0], geometry.m_vertices[i * 3 + 1], geometry.m_vertices[i * 3 + 2]);
                const AZ::Vector3 worldVertex = geometry.m_transform * localVertex;
                outVertices.push_back(worldToEntity.TransformPoint(worldVertex));
            }
            outIndices.reserve(outIndices.size() + geometry.m_indices.size());
            for (const AZ::u32 index : geometry.m_indices)
            {
                outIndices.push_back(baseVertex + index);
            }
        }
        return !outVertices.empty() && !outIndices.empty();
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

        FinishGroom(settings, gravity, vertices, strands, *hairSettings, outMaxDistanceSqHairToScalp);
        return hairSettings;
    }
} // namespace JoltHair
