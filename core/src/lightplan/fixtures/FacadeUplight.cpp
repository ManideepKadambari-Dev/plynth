#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A light in the ground that shines up an outer wall.
class FacadeUplight final : public LightFixtureType {
public:
    std::string_view id() const override { return "facade_uplight"; }
    std::string_view name() const override { return "Facade uplight"; }
    int sortKey() const override { return 140; }
    FixtureMount mount() const override { return FixtureMount::Standing; }
    LightRole role() const override { return LightRole::Accent; }
    LightKind kind() const override { return LightKind::Standing; }
    FixtureBeam beam() const override { return FixtureBeam::Up; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 30.0; }
    double lumens() const override { return 500.0; }
    std::string_view iesProfile() const override { return "downlight_narrow"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.12, 0.12, 0.0, 0.08, 0.0, 0.0, false},
            {true, 0.09, 0.09, 0.08, 0.085, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<FacadeUplight>());

}

}
