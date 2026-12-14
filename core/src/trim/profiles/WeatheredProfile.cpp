#include "plynth/core/DetailSizes.h"
#include "trim/ProfileSupport.h"

namespace plynth::profiles {

namespace {

// An outside sill: the top falls away from the wall by kSillSlopeDegrees so rain runs off, and a drip groove under
// the nose stops water running back to the wall.
class WeatheredProfile final : public BuiltInProfile {
public:
    WeatheredProfile() : BuiltInProfile(kWeatheredProfileId, "Weathered sill", 110) {}

    std::vector<Vec2> outline(double height, double depth) const override
    {
        const double drop = std::min(depth * std::tan(kSillSlopeDegrees * kPi / 180.0), 0.5 * height);
        const double groove = std::min(0.006, 0.15 * depth);
        const double grooveHeight = std::min(0.004, 0.3 * height);
        std::vector<Vec2> out;
        appendPoint(out, {0.0, 0.0});
        appendPoint(out, {depth - 2.0 * groove, 0.0});
        appendPoint(out, {depth - 2.0 * groove, grooveHeight});
        appendPoint(out, {depth - groove, grooveHeight});
        appendPoint(out, {depth - groove, 0.0});
        appendPoint(out, {depth, 0.0});
        appendPoint(out, {depth, height - drop});
        appendPoint(out, {0.0, height});
        finishOutline(out, height, depth);
        return out;
    }
};

const TrimProfileRegistrar registrar(std::make_unique<WeatheredProfile>());

}

}
