#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A shade on a cable over a table or an island.
class Pendant final : public LightFixtureType {
public:
    std::string_view id() const override { return "pendant"; }
    std::string_view name() const override { return "Pendant"; }
    int sortKey() const override { return 50; }
    FixtureMount mount() const override { return FixtureMount::Hanging; }
    LightRole role() const override { return LightRole::Task; }
    LightKind kind() const override { return LightKind::Ceiling; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 100.0; }
    double lumens() const override { return 600.0; }
    std::string_view iesProfile() const override { return "pendant"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, 0.03}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.3, 0.3, 0.02, 0.24, 0.0, 0.0, false},
            {true, 0.22, 0.22, 0.0, 0.02, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<Pendant>());

}

}
