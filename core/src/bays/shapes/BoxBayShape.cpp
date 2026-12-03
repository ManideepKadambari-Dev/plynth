#include "plynth/core/BayWindows.h"

#include <memory>

namespace plynth {

namespace {

// A square box: two side panes straight out from the wall and a front pane parallel to it.
class BoxBayShape final : public BayShape {
public:
    std::string_view id() const override { return "box"; }
    std::string_view name() const override { return "Box"; }
    int sortKey() const override { return 20; }

    std::vector<Vec2> outline(const BayWindow& bay) const override
    {
        const double half = bay.width / 2.0;
        return {{-half, 0.0}, {-half, bay.projection}, {half, bay.projection}, {half, 0.0}};
    }
};

const BayShapeRegistrar registrar(std::make_unique<BoxBayShape>());

}

}
