#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A small ceiling spot with a narrow beam for a shelf or a picture.
class AccentSpot final : public LightFixtureType {
public:
    std::string_view id() const override { return "accent_spot"; }
    std::string_view name() const override { return "Accent spot"; }
    int sortKey() const override { return 20; }
    FixtureMount mount() const override { return FixtureMount::Ceiling; }
    LightRole role() const override { return LightRole::Accent; }
    LightKind kind() const override { return LightKind::Ceiling; }
    FixtureBeam beam() const override { return FixtureBeam::Down; }
    std::string_view lightType() const override { return "spot"; }
    double beamAngle() const override { return 30.0; }
    double lumens() const override { return 400.0; }
    std::string_view iesProfile() const override { return "downlight_narrow"; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, -0.03}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.08, 0.08, -0.02, 0.0, 0.0, 0.0, false},
            {true, 0.05, 0.05, -0.023, -0.02, 0.0, 0.0, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<AccentSpot>());

}

}
