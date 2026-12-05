#include "plynth/core/LogWalls.h"

#include <cmath>
#include <memory>
#include <numbers>

namespace plynth {

namespace {

constexpr int kRoundSegments = 24;

// Round logs: a full circle of the log's diameter.
class RoundProfile final : public LogProfile {
public:
    std::string_view id() const override { return "round"; }
    std::string_view name() const override { return "Round"; }
    int sortKey() const override { return 10; }

    // A circle on the course's bottom, centred across the wall.
    std::vector<Vec2> section(double size) const override
    {
        std::vector<Vec2> out;
        const double r = size / 2.0;
        for (int k = 0; k < kRoundSegments; ++k) {
            const double a = -std::numbers::pi / 2.0 + 2.0 * std::numbers::pi * k / kRoundSegments;
            out.push_back({r * std::cos(a), r + r * std::sin(a)});
        }
        return out;
    }
};

const LogProfileRegistrar registrar(std::make_unique<RoundProfile>());

}

}
