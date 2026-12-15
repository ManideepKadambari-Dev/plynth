#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A light bar on the wall over kitchen units that lights the counter.
class CabinetStrip final : public LightFixtureType {
public:
    std::string_view id() const override { return "cabinet_strip"; }
    std::string_view name() const override { return "Cabinet strip"; }
    int sortKey() const override { return 90; }
    FixtureMount mount() const override { return FixtureMount::Wall; }
    LightRole role() const override { return LightRole::Task; }
    LightKind kind() const override { return LightKind::Wall; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "rect"; }
    std::array<double, 2> rectSize() const override { return {0.6, 0.03}; }
    double lumens() const override { return 780.0; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.03, -0.015}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.6, 0.03, -0.012, 0.012, 0.0, 0.015, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<CabinetStrip>());

}

}
