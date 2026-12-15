#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A low light on the wall that lights the floor at night.
class StepLight final : public LightFixtureType {
public:
    std::string_view id() const override { return "step_light"; }
    std::string_view name() const override { return "Step light"; }
    int sortKey() const override { return 110; }
    FixtureMount mount() const override { return FixtureMount::Wall; }
    LightRole role() const override { return LightRole::Accent; }
    LightKind kind() const override { return LightKind::Wall; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 120.0; }
    double lumens() const override { return 100.0; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.03, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.12, 0.03, -0.04, 0.04, 0.0, 0.015, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<StepLight>());

}

}
