#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A bare bulb hanging on a short cord, the makeshift light of poor and run down rooms. It lights almost all round.
class BareBulb final : public FixtureKind {
public:
    std::string_view id() const override { return "bare_bulb"; }
    std::string_view name() const override { return "Bare bulb"; }
    int sortKey() const override { return 15; }
    ItemSize size() const override { return {0.07, 0.07, 0.2}; }
    double defaultPower() const override { return 10.0; }
    bool lights() const override { return true; }
    double lightAngle() const override { return 170.0; }
};

const FixtureKindRegistrar registrar(std::make_unique<BareBulb>());

}

}
