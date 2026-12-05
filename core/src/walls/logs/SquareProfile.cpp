#include "plynth/core/LogWalls.h"

#include <memory>

namespace plynth {

namespace {

// Squared logs: hewn on all four sides.
class SquareProfile final : public LogProfile {
public:
    std::string_view id() const override { return "square"; }
    std::string_view name() const override { return "Square"; }
    int sortKey() const override { return 20; }

    // A square on the course's bottom, centred across the wall.
    std::vector<Vec2> section(double size) const override
    {
        const double h = size / 2.0;
        return {{-h, 0.0}, {h, 0.0}, {h, size}, {-h, size}};
    }
};

const LogProfileRegistrar registrar(std::make_unique<SquareProfile>());

}

}
