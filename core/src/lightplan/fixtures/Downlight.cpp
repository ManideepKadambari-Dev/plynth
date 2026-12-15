#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A round light set into the ceiling that shines straight down in a wide beam.
class Downlight final : public LightFixtureType {
public:
    std::string_view id() const override { return "downlight"; }
    std::string_view name() const override { return "Downlight"; }
    int sortKey() const override { return 10; }
    FixtureMount mount() const override { return FixtureMount::Ceiling; }
    LightRole role() const override { return LightRole::Main; }
    LightKind kind() const override { return LightKind::Ceiling; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 60.0; }
    double lumens() const override { return 800.0; }
    std::string_view iesProfile() const override { return "downlight_wide"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, -0.03}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.1, 0.1, -0.02, 0.0, 0.0, 0.0, false},
            {true, 0.07, 0.07, -0.023, -0.02, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<Downlight>());

}

}
