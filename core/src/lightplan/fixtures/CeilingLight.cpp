#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A flat round light fixed to the ceiling that lights the whole room.
class CeilingLight final : public LightFixtureType {
public:
    std::string_view id() const override { return "ceiling_light"; }
    std::string_view name() const override { return "Ceiling light"; }
    int sortKey() const override { return 40; }
    FixtureMount mount() const override { return FixtureMount::Ceiling; }
    LightRole role() const override { return LightRole::Main; }
    LightKind kind() const override { return LightKind::Ceiling; }
    FixtureBeam beam() const override { return FixtureBeam::All; }
    std::string_view lightType() const override { return "point"; }
    double lumens() const override { return 1200.0; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, -0.06}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.36, 0.36, -0.02, 0.0, 0.0, 0.0, false},
            {true, 0.34, 0.34, -0.08, -0.02, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<CeilingLight>());

}

}
