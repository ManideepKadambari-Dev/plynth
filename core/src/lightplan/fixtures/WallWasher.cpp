#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A ceiling light whose beam leans toward its front to light a wall evenly.
class WallWasher final : public LightFixtureType {
public:
    std::string_view id() const override { return "wall_washer"; }
    std::string_view name() const override { return "Wall washer"; }
    int sortKey() const override { return 30; }
    FixtureMount mount() const override { return FixtureMount::Ceiling; }
    LightRole role() const override { return LightRole::Accent; }
    LightKind kind() const override { return LightKind::Ceiling; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 90.0; }
    double lumens() const override { return 500.0; }
    std::string_view iesProfile() const override { return "wall_washer"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, -0.03}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.1, 0.1, -0.02, 0.0, 0.0, 0.0, false},
            {false, 0.07, 0.07, -0.023, -0.02, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<WallWasher>());

}

}
