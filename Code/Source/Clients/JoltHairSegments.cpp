#include <Clients/JoltHairSegments.h>

namespace JoltHair
{
    AZStd::vector<AZ::u32> BuildSegmentIndexPairs(const JPH::HairSettings& settings)
    {
        size_t segmentCount = 0;
        for (const JPH::HairSettings::RStrand& strand : settings.mRenderStrands)
        {
            if (strand.VertexCount() >= 2)
            {
                segmentCount += strand.VertexCount() - 1;
            }
        }

        AZStd::vector<AZ::u32> pairs;
        pairs.reserve(segmentCount * 2);
        for (const JPH::HairSettings::RStrand& strand : settings.mRenderStrands)
        {
            for (JPH::uint32 vertex = strand.mStartVtx; vertex + 1 < strand.mEndVtx; ++vertex)
            {
                pairs.push_back(vertex);
                pairs.push_back(vertex + 1);
            }
        }
        return pairs;
    }
} // namespace JoltHair
