#include "plynth/core/BayWindows.h"

#include <cmath>
#include <memory>
#include <numbers>

namespace plynth {

namespace {

// An arc of kBowPanes panes through both ends of the bay on the wall and its middle at the projection.
class BowBayShape final : public BayShape {
public:
    std::string_view id() const override { return "bow"; }
    std::string_view name() const override { return "Bow"; }
    int sortKey() const override { return 30; }

    std::vector<Vec2> outline(const BayWindow& bay) const override
    {
        const double half = bay.width / 2.0;
        const double p = bay.projection;
        const double radius = (half * half + p * p) / (2.0 * p);
        const double centreY = p - radius;
        double first = std::atan2(-centreY, -half);
        const double last = std::atan2(-centreY, half);
        if (first < last) first += 2.0 * std::numbers::pi;
        std::vector<Vec2> out{{-half, 0.0}};
        for (int i = 1; i < kBowPanes; ++i) {
            const double a = first + (last - first) * i / kBowPanes;
            out.push_back({radius * std::cos(a), centreY + radius * std::sin(a)});
        }
        out.push_back({half, 0.0});
        return out;
    }
};

const BayShapeRegistrar registrar(std::make_unique<BowBayShape>());

}

}
