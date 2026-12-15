#include "plynth/core/DetailSizes.h"
#include "trim/ProfileSupport.h"

namespace plynth::profiles {

namespace {

// A flush skirting: a flat board standing clear of the floor on a dark channel, as a shadow gap skirting bead gives.
// A thin bead at the back of the channel keeps the profile touching its box.
class ShadowGapBaseProfile final : public BuiltInProfile {
public:
    ShadowGapBaseProfile() : BuiltInProfile(kShadowGapBaseProfileId, "Shadow gap base", 100) {}

    std::vector<Vec2> outline(double height, double depth) const override
    {
        const double gap = std::min(kShadowGapWidth, 0.4 * height);
        const double bead = std::min(kShadowGapBead, 0.3 * depth);
        std::vector<Vec2> out;
        appendPoint(out, {0.0, 0.0});
        appendPoint(out, {bead, 0.0});
        appendPoint(out, {bead, gap});
        appendPoint(out, {depth, gap});
        appendPoint(out, {depth, height});
        appendPoint(out, {0.0, height});
        finishOutline(out, height, depth);
        return out;
    }
};

const TrimProfileRegistrar registrar(std::make_unique<ShadowGapBaseProfile>());

}

}
