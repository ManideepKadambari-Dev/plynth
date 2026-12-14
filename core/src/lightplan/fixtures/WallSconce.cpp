#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A light on the wall that throws light up and down.
class WallSconce final : public LightFixtureType {
public:
    std::string_view id() const override { return "wall_sconce"; }
    std::string_view name() const override { return "Wall sconce"; }
    int sortKey() const override { return 60; }
    FixtureMount mount() const override { return FixtureMount::Wall; }
    LightRole role() const override { return LightRole::Accent; }
    LightKind kind() const override { return LightKind::Wall; }
    FixtureBeam beam() const override { return FixtureBeam::All; }
    std::string_view lightType() const override { return "point"; }
    double lumens() const override { return 450.0; }
    std::string_view iesProfile() const override { return "sconce_up_down"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.07, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.1, 0.02, -0.15, 0.15, 0.0, 0.01, false},
            {false, 0.12, 0.1, -0.12, 0.12, 0.0, 0.07, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<WallSconce>());

}

}
