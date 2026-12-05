#include "plynth/core/LogWalls.h"

#include <cmath>
#include <memory>
#include <numbers>

namespace plynth {

namespace {

constexpr int kArcSegments = 16;

// D-shaped logs: sawn flat on the inside, round on the outside. x grows toward the outside face.
class DShapedProfile final : public LogProfile {
public:
    std::string_view id() const override { return "d_shaped"; }
    std::string_view name() const override { return "D-shaped"; }
    int sortKey() const override { return 30; }

    // A flat side at the inside and a half ellipse bulging to the outside.
    std::vector<Vec2> section(double size) const override
    {
        std::vector<Vec2> out;
        const double h = size / 2.0;
        for (int k = 0; k <= kArcSegments; ++k) {
            const double a = -std::numbers::pi / 2.0 + std::numbers::pi * k / kArcSegments;
            out.push_back({-h + size * std::cos(a), h + h * std::sin(a)});
        }
        return out;
    }
};

const LogProfileRegistrar registrar(std::make_unique<DShapedProfile>());

}

}
