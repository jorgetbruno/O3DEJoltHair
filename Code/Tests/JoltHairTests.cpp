#include <AzTest/AzTest.h>
#include <AzCore/UnitTest/TestTypes.h>

#include <AzCore/JSON/document.h>
#include <AzCore/Serialization/Json/JsonSerialization.h>

#include <Clients/JoltHairAllocator.h>
#include <Clients/JoltHairGroomBuilder.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/Hair/RegisterHair.h>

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
            // This module's Jolt hooks are its own and start null; the groom builder
            // allocates Jolt containers immediately. See JoltHairAllocator.h.
            JoltHairAllocator::Install();

            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
            JPH::RegisterHair(); // hair types are opt-in while the solver is in development
        }

        void TearDown() override
        {
            JPH::UnregisterTypes();
            delete JPH::Factory::sInstance;
            JPH::Factory::sInstance = nullptr;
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

} // namespace JoltHair
