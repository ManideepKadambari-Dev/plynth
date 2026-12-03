#include "columns/ColumnShapeSupport.h"

namespace plynth::columnshapes {

namespace {

// A square section: width is the side.
class SquareColumn final : public BuiltInShape {
public:
    SquareColumn() : BuiltInShape("square", "Square", 20) {}

    std::vector<Vec2> section(double width, double topWidth, double t) const override
    {
        const double h = widthAt(width, topWidth, t) / 2.0;
        return {{-h, -h}, {h, -h}, {h, h}, {-h, h}};
    }
};

const ColumnShapeRegistrar registrar(std::make_unique<SquareColumn>());

}

}
