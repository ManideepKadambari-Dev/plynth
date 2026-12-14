#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A standing lamp with a shade, beside a sofa or a chair.
class FloorLamp final : public LightFixtureType {
public:
    std::string_view id() const override { return "floor_lamp"; }
    std::string_view name() const override { return "Floor lamp"; }
    int sortKey() const override { return 100; }
    FixtureMount mount() const override { return FixtureMount::Standing; }
    LightRole role() const override { return LightRole::Task; }
    LightKind kind() const override { return LightKind::Standing; }
    FixtureBeam beam() const override { return FixtureBeam::All; }
    std::string_view lightType() const override { return "point"; }
    double lumens() const override { return 800.0; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.28, 0.28, 0.0, 0.03, 0.0, 0.0, false},
            {true, 0.03, 0.03, 0.03, 1.38, 0.0, 0.0, false},
            {true, 0.4, 0.4, 1.35, 1.65, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<FloorLamp>());

}

}
