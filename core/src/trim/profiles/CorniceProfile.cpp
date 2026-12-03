#include "trim/ProfileSupport.h"

namespace plynth::profiles {

namespace {

// A cornice: a small lip at the wall, a concave cove up to the crown, then the overhanging crown with a drip.
class CorniceProfile final : public BuiltInProfile {
public:
    CorniceProfile() : BuiltInProfile(kCorniceProfileId, "Cornice", 80) {}

    std::vector<Vec2> outline(double height, double depth) const override
    {
        std::vector<Vec2> out;
        appendPoint(out, {0.0, 0.0});
        appendPoint(out, {0.35 * depth, 0.0});
        appendEllipseArc(out, {0.85 * depth, 0.15 * height}, 0.5 * depth, 0.4 * height, kPi, kPi / 2.0,
                         ellipseSegments(0.5 * depth, 0.4 * height, kPi / 2.0));
        appendPoint(out, {depth, 0.6 * height});
        appendPoint(out, {depth, 0.8 * height});
        appendPoint(out, {0.9 * depth, height});
        appendPoint(out, {0.0, height});
        finishOutline(out, height, depth);
        return out;
    }
};

const TrimProfileRegistrar registrar(std::make_unique<CorniceProfile>());

}

}
