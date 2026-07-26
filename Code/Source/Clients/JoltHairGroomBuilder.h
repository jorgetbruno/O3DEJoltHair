#pragma once

#include <AzCore/Math/Vector2.h>
#include <AzCore/Memory/SystemAllocator.h>
#include <AzCore/RTTI/RTTI.h>
#include <AzCore/RTTI/ReflectContext.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Hair/HairSettings.h>

namespace JoltHair
{
    //! A rectangular patch of hair, described by numbers rather than by an asset.
    //!
    //! Jolt's own hair sample loads a groom, a scalp mesh, a skeleton and per-vertex
    //! skin weights from binary assets. O3DE has no importer for any of that, and
    //! writing one is a bigger job than the simulation it would feed - so this builds a
    //! groom procedurally instead. It is enough to see hair swing, collide and settle,
    //! which is what the simulation needs to prove; it is not a way to ship a character.
    struct JoltHairGroomSettings
    {
        AZ_CLASS_ALLOCATOR(JoltHairGroomSettings, AZ::SystemAllocator);
        AZ_TYPE_INFO(JoltHairGroomSettings, "{9E4C1A73-5D82-4F16-B0A9-6C3E8D2F5714}");
        static void Reflect(AZ::ReflectContext* context);

        //! Size of the scalp patch the strands grow from, in metres.
        AZ::Vector2 m_scalpSize = AZ::Vector2(0.2f, 0.2f);

        //! Strands across the patch in each direction. The total is the square of this.
        AZ::u32 m_strandsPerSide = 8;

        //! Vertices per strand. More is smoother and slower; Jolt resamples every strand
        //! to this count so they all cost the same.
        AZ::u32 m_verticesPerStrand = 8;

        //! Length of each strand, in metres.
        float m_strandLength = 0.35f;

        //! Radius used for strand-to-world collision.
        float m_hairRadius = 0.005f;

        //! Fraction of strands actually simulated; the rest are carried along by their
        //! simulated neighbours. Jolt's own default is 0.1, which needs far more strands
        //! than a procedural patch has to look right, so this defaults to simulating all
        //! of them.
        float m_simulatedFraction = 1.0f;

        bool m_enableCollision = true;
        float m_linearDamping = 2.0f;
        float m_angularDamping = 2.0f;
    };

    //! Builds the Jolt settings for a groom. Returns null (and warns) when the numbers
    //! do not describe a groom - fewer than two vertices in a strand has no direction to
    //! bend in, and a zero-area scalp has nowhere to attach.
    //!
    //! @param outMaxDistanceSqHairToScalp How far the furthest strand root ended up from
    //!        the scalp mesh; Jolt reports it so a mismatched groom and scalp can be
    //!        spotted. Should be ~0 for a procedural groom, where both are generated
    //!        from the same rectangle.
    JPH::Ref<JPH::HairSettings> BuildProceduralGroom(
        const JoltHairGroomSettings& settings, const AZ::Vector3& gravity, float& outMaxDistanceSqHairToScalp);
} // namespace JoltHair
