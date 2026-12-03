#include "plynth/core/BayWindows.h"

#include <cmath>
#include <memory>
#include <numbers>

namespace plynth {

namespace {

// Three panes: a front pane parallel to the wall and two side panes leaving the wall at the bay's angle.
class CantedBayShape final : public BayShape {
public:
    std::string_view id() const override { return "canted"; }
    std::string_view name() const override { return "Canted"; }
    int sortKey() const override { return 10; }
    bool usesAngle() const override { return true; }

    std::vector<Vec2> outline(const BayWindow& bay) const override
    {
        const double half = bay.width / 2.0;
        const double run = bay.projection / std::tan(bay.angle * std::numbers::pi / 180.0);
        return {{-half, 0.0}, {-half + run, bay.projection}, {half - run, bay.projection}, {half, 0.0}};
    }
};

const BayShapeRegistrar registrar(std::make_unique<CantedBayShape>());

}

}
