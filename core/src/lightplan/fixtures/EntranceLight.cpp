#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A lantern on the wall beside an outer door.
class EntranceLight final : public LightFixtureType {
public:
    std::string_view id() const override { return "entrance_light"; }
    std::string_view name() const override { return "Entrance light"; }
    int sortKey() const override { return 120; }
    FixtureMount mount() const override { return FixtureMount::Wall; }
    LightRole role() const override { return LightRole::Main; }
    LightKind kind() const override { return LightKind::Wall; }
    FixtureBeam beam() const override { return FixtureBeam::All; }
    std::string_view lightType() const override { return "point"; }
    double lumens() const override { return 600.0; }
    std::string_view iesProfile() const override { return "sconce_up_down"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.09, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.12, 0.02, -0.18, 0.18, 0.0, 0.01, false},
            {false, 0.14, 0.14, -0.15, 0.15, 0.0, 0.09, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<EntranceLight>());

}

}
