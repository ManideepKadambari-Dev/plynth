#include "trim/ProfileSupport.h"

namespace plynth::profiles {

namespace {

// A string course: a full face below, a step back above it, and a chamfered top.
class StringCourseProfile final : public BuiltInProfile {
public:
    StringCourseProfile() : BuiltInProfile(kStringCourseProfileId, "String course", 70) {}

    std::vector<Vec2> outline(double height, double depth) const override
    {
        std::vector<Vec2> out;
        appendPoint(out, {0.0, 0.0});
        appendPoint(out, {depth, 0.0});
        appendPoint(out, {depth, 0.35 * height});
        appendPoint(out, {0.6 * depth, 0.35 * height});
        appendPoint(out, {0.6 * depth, 0.85 * height});
        appendPoint(out, {0.8 * depth, height});
        appendPoint(out, {0.0, height});
        finishOutline(out, height, depth);
        return out;
    }
};

const TrimProfileRegistrar registrar(std::make_unique<StringCourseProfile>());

}

}
