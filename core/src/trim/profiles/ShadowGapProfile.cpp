#include "plynth/core/DetailSizes.h"
#include "trim/ProfileSupport.h"

namespace plynth::profiles {

namespace {

// A flush lining that stops short of the ceiling: a flat board with a dark channel along its top, as a shadow gap
// bead leaves under a plasterboard ceiling. A thin bead at the back of the channel keeps the profile touching its box.
class ShadowGapProfile final : public BuiltInProfile {
public:
    ShadowGapProfile() : BuiltInProfile(kShadowGapProfileId, "Shadow gap", 90) {}

    std::vector<Vec2> outline(double height, double depth) const override
    {
        const double gap = std::min(kShadowGapWidth, 0.4 * height);
        const double bead = std::min(kShadowGapBead, 0.3 * depth);
        std::vector<Vec2> out;
        appendPoint(out, {0.0, 0.0});
        appendPoint(out, {depth, 0.0});
        appendPoint(out, {depth, height - gap});
        appendPoint(out, {bead, height - gap});
        appendPoint(out, {bead, height});
        appendPoint(out, {0.0, height});
        finishOutline(out, height, depth);
        return out;
    }
};

const TrimProfileRegistrar registrar(std::make_unique<ShadowGapProfile>());

}

}
