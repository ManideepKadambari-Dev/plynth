#include "plynth/core/Stairs.h"
#include "plynth/core/commands/GroundCommands.h"
#include "stairs/StairSupport.h"

namespace plynth::stairs {

namespace {

// One sloped walkway straight ahead, as steep as kMaxRampSlope allows.
class RampStair final : public BuiltInStair {
public:
    RampStair() : BuiltInStair(kRampStairId, "Ramp", 50, false) {}

protected:
    StairShape rightShape(const StairInput& input) const override
    {
        const double length = input.rise / kMaxRampSlope;
        const double half = input.width / 2.0;
        StairStep ramp = box(StairPart::Step, -half, half, 0.0, length, 0.0, input.rise);
        for (const Vec2& p : ramp.outline) ramp.slopedTop.push_back(p.y > length / 2.0 ? input.rise : 0.0);
        StairShape shape;
        shape.steps.push_back(std::move(ramp));
        shape.walkLine = {{0.0, 0.0}, {0.0, length}};
        return shape;
    }
};

const StairTypeRegistrar registrar(std::make_unique<RampStair>());

}

}
