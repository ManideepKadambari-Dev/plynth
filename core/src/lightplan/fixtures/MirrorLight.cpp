#include "plynth/core/LightFixtures.h"

#include <memory>

namespace plynth {

namespace {

// An upright light bar beside a mirror that lights the face evenly.
class MirrorLight final : public LightFixtureType {
public:
    std::string_view id() const override { return "mirror_light"; }
    std::string_view name() const override { return "Mirror light"; }
    int sortKey() const override { return 80; }
    FixtureMount mount() const override { return FixtureMount::Wall; }
    LightRole role() const override { return LightRole::Task; }
    LightKind kind() const override { return LightKind::Wall; }
    FixtureBeam beam() const override { return FixtureBeam::Forward; }
    std::string_view lightType() const override { return "rect"; }
    std::array<double, 2> rectSize() const override { return {0.04, 0.4}; }
    double lumens() const override { return 400.0; }
    std::array<double, 3> lightOffset() const override { return {0.0, 0.045, 0.0}; }
    std::vector<FixturePiece> pieces() const override
    {
        return {
            {false, 0.05, 0.04, -0.2, 0.2, 0.0, 0.02, true},
        };
    }
};

const LightFixtureRegistrar registrar(std::make_unique<MirrorLight>());

}

}
