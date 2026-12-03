#include "columns/ColumnShapeSupport.h"

namespace plynth::columnshapes {

namespace {

// A round column that narrows toward the top, to three quarters of its foot width unless the column sets a top width.
class TaperedColumn final : public BuiltInShape {
public:
    TaperedColumn() : BuiltInShape("tapered", "Tapered", 30) {}

    double defaultTopWidth(double width) const override { return width * 0.75; }

    std::vector<Vec2> section(double width, double topWidth, double t) const override
    {
        return regularRing(roundCorners(width, topWidth), widthAt(width, topWidth, t) / 2.0, 0.0);
    }
};

const ColumnShapeRegistrar registrar(std::make_unique<TaperedColumn>());

}

}
