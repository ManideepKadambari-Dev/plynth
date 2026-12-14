#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A reading light on the wall beside a bed.
class BedsideLight final : public LightFixtureType {
public:
    std::string_view id() const override { return "bedside_light"; }
    std::string_view name() const override { return "Bedside light"; }
    int sortKey() const override { return 70; }
    FixtureMount mount() const override { return FixtureMount::Wall; }
    LightRole role() const override { return LightRole::Task; }
    LightKind kind() const override { return LightKind::Wall; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 80.0; }
    double lumens() const override { return 400.0; }
    std::string_view iesProfile() const override { return "downlight_wide"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.12, -0.05}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.08, 0.02, -0.06, 0.06, 0.0, 0.01, false},
            {false, 0.02, 0.12, -0.01, 0.01, 0.0, 0.07, false},
            {true, 0.1, 0.1, -0.08, 0.0, 0.0, 0.12, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<BedsideLight>());

}

}
