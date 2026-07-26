#include <AzTest/AzTest.h>
#include <AzCore/UnitTest/TestTypes.h>

#include <AzCore/JSON/document.h>
#include <AzCore/Serialization/Json/JsonSerialization.h>

#include <Clients/JoltHairGroomBuilder.h>
#include <Clients/JoltHairJoltRuntime.h>
#include <Clients/JoltHairSegments.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>

namespace JoltHair
{
    //! The groom builder, which is the half of this gem that runs on the CPU.
    //!
    //! Everything downstream of it - the compute system, the shaders, the simulation -
    //! needs a D3D12 device and so cannot run in a unit test. What can be checked here
    //! is that the groom handed to Jolt is well formed, because a malformed one fails
    //! inside a compute shader where there is nothing useful to read.
    class JoltHairGroomTests : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            // Through the same helper production uses, deliberately. This fixture used
            // to set the factory up by hand, which meant it proved nothing about
            // whether the gem itself ever did - and it did not, so entering game mode
            // dereferenced a null Factory::sInstance inside RegisterHair.
            JoltHairJoltRuntime::EnsureInstalled();
        }

        void TearDown() override
        {
            // Symmetric with SetUp, and the same call the module destructors make.
            // Without it the factory and the type registrations outlive the AZ
            // allocator they came from, and the process aborts on the way out with
            // nothing printed.
            JoltHairJoltRuntime::Shutdown();
        }

        static JoltHairGroomSettings SmallGroom()
        {
            JoltHairGroomSettings settings;
            settings.m_strandsPerSide = 4;
            settings.m_verticesPerStrand = 6;
            settings.m_strandLength = 0.3f;
            settings.m_scalpSize = AZ::Vector2(0.2f, 0.2f);
            settings.m_simulatedFraction = 1.0f;
            return settings;
        }

        static AZ::Vector3 DownwardGravity()
        {
            return AZ::Vector3(0.0f, 0.0f, -9.81f);
        }
    };

    TEST_F(JoltHairGroomTests, AGroomHasAStrandPerGridPointAndAScalpToGrowFrom)
    {
        float maxDistanceSq = -1.0f;
        JPH::Ref<JPH::HairSettings> hair = BuildProceduralGroom(SmallGroom(), DownwardGravity(), maxDistanceSq);
        ASSERT_NE(hair, nullptr);

        // 4x4 strands, and a scalp of two triangles for their roots to be skinned to.
        EXPECT_EQ(hair->mRenderStrands.size(), 16u);
        EXPECT_EQ(hair->mScalpVertices.size(), 4u);
        EXPECT_EQ(hair->mScalpTriangles.size(), 2u);
        EXPECT_EQ(hair->mMaterials.size(), 1u);

        // Every scalp vertex is bound to the single joint, or Jolt would skin the scalp
        // to a joint that does not exist.
        ASSERT_EQ(hair->mScalpInverseBindPose.size(), 1u);
        EXPECT_EQ(hair->mScalpNumSkinWeightsPerVertex, 1u);
        ASSERT_EQ(hair->mScalpSkinWeights.size(), hair->mScalpVertices.size());
        for (const JPH::HairSettings::SkinWeight& weight : hair->mScalpSkinWeights)
        {
            EXPECT_EQ(weight.mJointIdx, 0u);
            EXPECT_FLOAT_EQ(weight.mWeight, 1.0f);
        }
    }

    TEST_F(JoltHairGroomTests, StrandRootsSitOnTheScalpTheyAreAttachedTo)
    {
        float maxDistanceSq = -1.0f;
        JPH::Ref<JPH::HairSettings> hair = BuildProceduralGroom(SmallGroom(), DownwardGravity(), maxDistanceSq);
        ASSERT_NE(hair, nullptr);

        // Jolt measures how far each root ended up from the scalp mesh and hands the
        // worst case back. A procedural groom generates both from the same rectangle, so
        // anything but ~0 means the two have drifted apart - which in an authored groom
        // is the usual reason hair floats off a head.
        EXPECT_GE(maxDistanceSq, 0.0f);
        EXPECT_LT(maxDistanceSq, 1.0e-6f);
    }

    TEST_F(JoltHairGroomTests, EveryStrandIsSimulatedWhenTheFractionIsOne)
    {
        JoltHairGroomSettings settings = SmallGroom();
        settings.m_simulatedFraction = 1.0f;

        float maxDistanceSq = 0.0f;
        JPH::Ref<JPH::HairSettings> hair = BuildProceduralGroom(settings, DownwardGravity(), maxDistanceSq);
        ASSERT_NE(hair, nullptr);

        // Jolt's own default simulates a tenth of the strands and carries the rest along,
        // which needs far more strands than a procedural patch has before it looks like
        // hair rather than like a comb. The builder overrides that default, so this pins
        // it: sim strands and render strands match.
        EXPECT_EQ(hair->mSimStrands.size(), hair->mRenderStrands.size());
        EXPECT_FALSE(hair->mSimVertices.empty());
    }

    TEST_F(JoltHairGroomTests, SettingsThatDoNotDescribeAGroomAreRejected)
    {
        // Each of these fails inside a compute shader if it is allowed through, so the
        // builder refuses them where there is still somewhere to report it.
        float maxDistanceSq = 0.0f;

        JoltHairGroomSettings singleVertex = SmallGroom();
        singleVertex.m_verticesPerStrand = 1; // a strand with no direction to bend in
        EXPECT_EQ(BuildProceduralGroom(singleVertex, DownwardGravity(), maxDistanceSq), nullptr);

        JoltHairGroomSettings singleStrand = SmallGroom();
        singleStrand.m_strandsPerSide = 1; // the grid divides by (strandsPerSide - 1)
        EXPECT_EQ(BuildProceduralGroom(singleStrand, DownwardGravity(), maxDistanceSq), nullptr);

        JoltHairGroomSettings noLength = SmallGroom();
        noLength.m_strandLength = 0.0f;
        EXPECT_EQ(BuildProceduralGroom(noLength, DownwardGravity(), maxDistanceSq), nullptr);

        JoltHairGroomSettings flatScalp = SmallGroom();
        flatScalp.m_scalpSize = AZ::Vector2(0.0f, 0.2f); // no area to attach to
        EXPECT_EQ(BuildProceduralGroom(flatScalp, DownwardGravity(), maxDistanceSq), nullptr);
    }

    TEST_F(JoltHairGroomTests, TheGroomScalesWithItsStrandAndVertexCounts)
    {
        JoltHairGroomSettings small = SmallGroom();
        JoltHairGroomSettings large = SmallGroom();
        large.m_strandsPerSide = 8;
        large.m_verticesPerStrand = 10;

        float maxDistanceSq = 0.0f;
        JPH::Ref<JPH::HairSettings> smallHair = BuildProceduralGroom(small, DownwardGravity(), maxDistanceSq);
        JPH::Ref<JPH::HairSettings> largeHair = BuildProceduralGroom(large, DownwardGravity(), maxDistanceSq);
        ASSERT_NE(smallHair, nullptr);
        ASSERT_NE(largeHair, nullptr);

        EXPECT_EQ(smallHair->mRenderStrands.size(), 16u);
        EXPECT_EQ(largeHair->mRenderStrands.size(), 64u);
        EXPECT_GT(largeHair->mRenderVertices.size(), smallHair->mRenderVertices.size());
    }

    //! The demo level stores groom settings by field name. A rename would not fail to
    //! load - it would silently fall back to defaults, which is the quiet version of
    //! this bug and the hardest to spot in a viewport. This pins the names the level
    //! actually writes.
    TEST_F(JoltHairGroomTests, TheFieldNamesTheDemoLevelWritesStillLoad)
    {
        const char* levelPayload = R"JSON({
            "ScalpSize": [0.25, 0.25],
            "StrandsPerSide": 8,
            "VerticesPerStrand": 14,
            "StrandLength": 1.2,
            "LinearDamping": 0.4,
            "AngularDamping": 0.4
        })JSON";

        rapidjson::Document doc;
        ASSERT_FALSE(doc.Parse(levelPayload).HasParseError());

        JoltHairGroomSettings settings;
        const auto result = AZ::JsonSerialization::Load(settings, doc);
        ASSERT_NE(AZ::JsonSerializationResult::Processing::Halted, result.GetProcessing());

        EXPECT_EQ(settings.m_strandsPerSide, 8u);
        EXPECT_EQ(settings.m_verticesPerStrand, 14u);
        EXPECT_FLOAT_EQ(settings.m_strandLength, 1.2f);
        EXPECT_FLOAT_EQ(settings.m_linearDamping, 0.4f);
        EXPECT_FLOAT_EQ(settings.m_angularDamping, 0.4f);
        EXPECT_TRUE(settings.m_scalpSize.IsClose(AZ::Vector2(0.25f, 0.25f)));
    }

    //! The crash this gem shipped with, reduced to a test.
    //!
    //! Jolt is statically linked per module, so JPH::Factory::sInstance is this
    //! module's own and starts null - the physics gem building one does nothing here.
    //! Registering the hair types went straight through it, which surfaced as an
    //! access violation inside Factory::Find on the first tick of game mode. The
    //! fixture above now installs the globals the same way the gem does, so this
    //! checks the thing that was actually missing.
    TEST_F(JoltHairGroomTests, ThisModuleHasItsOwnJoltFactoryWithTheHairTypesRegistered)
    {
        ASSERT_NE(JPH::Factory::sInstance, nullptr)
            << "this module's Jolt factory was never created";

        // RegisterHair puts the hair settings type in the factory; without it, anything
        // that serializes or reflects hair finds nothing.
        EXPECT_NE(JPH::Factory::sInstance->Find("HairSettings"), nullptr)
            << "the hair types are not registered in this module's factory";

        // Idempotent, and does not replace a live factory - a second one would strand
        // every type registered in the first.
        const JPH::Factory* before = JPH::Factory::sInstance;
        JoltHairJoltRuntime::EnsureInstalled();
        EXPECT_EQ(JPH::Factory::sInstance, before);
    }

    //! The static half of the ribbon draw: the segment index pairs the vertex shader
    //! pulls geometry through. A wrong pair does not crash anything - it silently
    //! draws a ribbon between two unrelated points, which on a full groom just looks
    //! like bad hair. Only the indices themselves can prove they are right.
    TEST_F(JoltHairGroomTests, SegmentPairsChainEachStrandAndNeverCrossStrands)
    {
        float maxDistanceSq = 0.0f;
        JPH::Ref<JPH::HairSettings> hair = BuildProceduralGroom(SmallGroom(), DownwardGravity(), maxDistanceSq);
        ASSERT_NE(hair, nullptr);

        const AZStd::vector<AZ::u32> pairs = BuildSegmentIndexPairs(*hair);
        ASSERT_FALSE(pairs.empty());
        ASSERT_EQ(pairs.size() % 2, 0u);

        // Total segments: per strand, one fewer than its vertex count.
        size_t expectedSegments = 0;
        for (const JPH::HairSettings::RStrand& strand : hair->mRenderStrands)
        {
            expectedSegments += strand.VertexCount() - 1;
        }
        EXPECT_EQ(pairs.size() / 2, expectedSegments);

        // Every pair is consecutive (a strand is a chain, not a soup), in range, and
        // stays inside one strand.
        for (size_t i = 0; i < pairs.size(); i += 2)
        {
            EXPECT_EQ(pairs[i] + 1, pairs[i + 1]) << "pair " << i / 2;
            EXPECT_LT(pairs[i + 1], hair->mRenderVertices.size());

            bool insideOneStrand = false;
            for (const JPH::HairSettings::RStrand& strand : hair->mRenderStrands)
            {
                if (pairs[i] >= strand.mStartVtx && pairs[i + 1] < strand.mEndVtx)
                {
                    insideOneStrand = true;
                    break;
                }
            }
            EXPECT_TRUE(insideOneStrand) << "pair " << i / 2 << " spans two strands";
        }

        // Six vertices per segment is what the draw call must ask for.
        EXPECT_EQ(RibbonVertexCount(pairs.size()), pairs.size() / 2 * 6);
    }

    //! Grooms grown from a mesh: the milestone-three path that puts fur on anything
    //! with a Mesh component.
    class JoltHairMeshGroomTests : public JoltHairGroomTests
    {
    protected:
        //! A unit quad in the XY plane, two CCW triangles, normal +Z.
        static void MakeQuad(AZStd::vector<AZ::Vector3>& outVertices, AZStd::vector<AZ::u32>& outIndices)
        {
            outVertices = {
                AZ::Vector3(0.0f, 0.0f, 0.0f), AZ::Vector3(1.0f, 0.0f, 0.0f),
                AZ::Vector3(1.0f, 1.0f, 0.0f), AZ::Vector3(0.0f, 1.0f, 0.0f),
            };
            outIndices = { 0, 1, 2, 0, 2, 3 };
        }

        static JoltHairGroomSettings MeshGroom()
        {
            JoltHairGroomSettings settings = SmallGroom();
            settings.m_source = JoltHairGroomSource::EntityRenderMesh;
            settings.m_strandCount = 50;
            return settings;
        }
    };

    TEST_F(JoltHairMeshGroomTests, StrandsGrowFromTheSurfaceAlongItsNormal)
    {
        AZStd::vector<AZ::Vector3> vertices;
        AZStd::vector<AZ::u32> indices;
        MakeQuad(vertices, indices);

        float maxDistanceSq = -1.0f;
        JPH::Ref<JPH::HairSettings> hair =
            BuildGroomFromMesh(MeshGroom(), DownwardGravity(), vertices, indices, maxDistanceSq);
        ASSERT_NE(hair, nullptr);

        EXPECT_EQ(hair->mRenderStrands.size(), 50u);
        // The mesh is the scalp, verbatim.
        EXPECT_EQ(hair->mScalpVertices.size(), 4u);
        EXPECT_EQ(hair->mScalpTriangles.size(), 2u);
        // Roots are sampled on the scalp itself, so the worst root-to-scalp distance
        // Jolt reports must be ~0 - the "hair floats off the head" detector.
        EXPECT_GE(maxDistanceSq, 0.0f);
        EXPECT_LT(maxDistanceSq, 1.0e-6f);
    }

    TEST_F(JoltHairMeshGroomTests, TheSameMeshAlwaysGrowsTheSameGroom)
    {
        AZStd::vector<AZ::Vector3> vertices;
        AZStd::vector<AZ::u32> indices;
        MakeQuad(vertices, indices);

        float maxDistanceSq = 0.0f;
        JPH::Ref<JPH::HairSettings> first =
            BuildGroomFromMesh(MeshGroom(), DownwardGravity(), vertices, indices, maxDistanceSq);
        JPH::Ref<JPH::HairSettings> second =
            BuildGroomFromMesh(MeshGroom(), DownwardGravity(), vertices, indices, maxDistanceSq);
        ASSERT_NE(first, nullptr);
        ASSERT_NE(second, nullptr);

        // A level must grow the same fur every time it loads.
        ASSERT_EQ(first->mRenderVertices.size(), second->mRenderVertices.size());
        for (size_t i = 0; i < first->mRenderVertices.size(); ++i)
        {
            EXPECT_FLOAT_EQ(first->mRenderVertices[i].mPosition.x, second->mRenderVertices[i].mPosition.x);
            EXPECT_FLOAT_EQ(first->mRenderVertices[i].mPosition.y, second->mRenderVertices[i].mPosition.y);
            EXPECT_FLOAT_EQ(first->mRenderVertices[i].mPosition.z, second->mRenderVertices[i].mPosition.z);
        }
    }

    TEST_F(JoltHairMeshGroomTests, AMeshWithNoAreaGrowsNothing)
    {
        // Three coincident points: triangles, but no surface.
        AZStd::vector<AZ::Vector3> vertices = {
            AZ::Vector3::CreateZero(), AZ::Vector3::CreateZero(), AZ::Vector3::CreateZero()
        };
        AZStd::vector<AZ::u32> indices = { 0, 1, 2 };

        float maxDistanceSq = 0.0f;
        EXPECT_EQ(BuildGroomFromMesh(MeshGroom(), DownwardGravity(), vertices, indices, maxDistanceSq), nullptr);

        AZStd::vector<AZ::Vector3> empty;
        AZStd::vector<AZ::u32> emptyIndices;
        EXPECT_EQ(BuildGroomFromMesh(MeshGroom(), DownwardGravity(), empty, emptyIndices, maxDistanceSq), nullptr);
    }

} // namespace JoltHair
