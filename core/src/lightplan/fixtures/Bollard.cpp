#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A short post that lights a path.
class Bollard final : public LightFixtureType {
public:
    std::string_view id() const override { return "bollard"; }
    std::string_view name() const override { return "Bollard"; }
    int sortKey() const override { return 130; }
    FixtureMount mount() const override { return FixtureMount::Standing; }
    LightRole role() const override { return LightRole::Accent; }
    LightKind kind() const override { return LightKind::Standing; }
    FixtureBeam beam() const override { return FixtureBeam::All; }
    std::string_view lightType() const override { return "point"; }
    double lumens() const override { return 400.0; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.0, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {true, 0.15, 0.15, 0.0, 0.75, 0.0, 0.0, false},
            {true, 0.14, 0.14, 0.75, 0.85, 0.0, 0.0, true},
            {true, 0.16, 0.16, 0.85, 0.9, 0.0, 0.0, false},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<Bollard>());

}

}
