#pragma once

#include <AzCore/std/containers/vector.h>
#include <AzCore/base.h>

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Hair/HairSettings.h>

namespace JoltHair
{
    //! One entry per strand segment: the indices of its two end vertices in the render
    //! positions buffer. This is the static half of the ribbon draw - the GPU pulls a
    //! segment per six output vertices and reads both endpoint positions through it -
    //! and it only changes when the groom does.
    //!
    //! Flat u32 pairs rather than a struct, because it goes straight into a
    //! StructuredBuffer<uint2> and a struct would only restate that layout.
    AZStd::vector<AZ::u32> BuildSegmentIndexPairs(const JPH::HairSettings& settings);

    //! Vertices the ribbon draw emits for a segment list built above: two triangles per
    //! segment.
    inline AZ::u32 RibbonVertexCount(size_t segmentPairCount)
    {
        return static_cast<AZ::u32>(segmentPairCount / 2) * 6;
    }
} // namespace JoltHair
