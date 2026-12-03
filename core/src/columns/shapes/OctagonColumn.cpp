#include "columns/ColumnShapeSupport.h"

namespace plynth::columnshapes {

namespace {

// An eight sided section with flat sides facing the axes: width is the distance across the flats.
class OctagonColumn final : public BuiltInShape {
public:
    OctagonColumn() : BuiltInShape("octagon", "Octagon", 40) {}

    std::vector<Vec2> section(double width, double topWidth, double t) const override
    {
        const double across = widthAt(width, topWidth, t);
        const double reach = across / 2.0 / std::cos(std::numbers::pi / 8.0);
        return regularRing(8, reach, std::numbers::pi / 8.0);
    }
};

const ColumnShapeRegistrar registrar(std::make_unique<OctagonColumn>());

}

}
