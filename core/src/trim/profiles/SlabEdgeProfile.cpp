#include "trim/ProfileSupport.h"

namespace plynth::profiles {

namespace {

// A slab edge band: a flat fascia with a small chamfer on its top front edge and a drip groove under its bottom, so
// rain drops clear of the wall below.
class SlabEdgeProfile final : public BuiltInProfile {
public:
    SlabEdgeProfile() : BuiltInProfile(kSlabEdgeProfileId, "Slab edge", 120) {}

    std::vector<Vec2> outline(double height, double depth) const override
    {
        const double groove = std::min(0.008, 0.25 * depth);
        const double grooveHeight = std::min(0.006, 0.25 * height);
        const double chamfer = std::min(0.003, 0.25 * std::min(height, depth));
        const double start = depth - 2.0 * groove;
        std::vector<Vec2> out;
        appendPoint(out, {0.0, 0.0});
        appendPoint(out, {start, 0.0});
        appendPoint(out, {start, grooveHeight});
        appendPoint(out, {start + groove, grooveHeight});
        appendPoint(out, {start + groove, 0.0});
        appendPoint(out, {depth, 0.0});
        appendPoint(out, {depth, height - chamfer});
        appendPoint(out, {depth - chamfer, height});
        appendPoint(out, {0.0, height});
        finishOutline(out, height, depth);
        return out;
    }
};

const TrimProfileRegistrar registrar(std::make_unique<SlabEdgeProfile>());

}

}
