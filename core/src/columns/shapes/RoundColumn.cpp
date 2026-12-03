#include "columns/ColumnShapeSupport.h"

namespace plynth::columnshapes {

namespace {

// A circular section: width is the diameter.
class RoundColumn final : public BuiltInShape {
public:
    RoundColumn() : BuiltInShape("round", "Round", 10) {}

    std::vector<Vec2> section(double width, double topWidth, double t) const override
    {
        return regularRing(roundCorners(width, topWidth), widthAt(width, topWidth, t) / 2.0, 0.0);
    }
};

const ColumnShapeRegistrar registrar(std::make_unique<RoundColumn>());

}

}
