#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A round recessed light that shines straight down.
class Downlight final : public FixtureKind {
public:
    std::string_view id() const override { return "downlight"; }
    std::string_view name() const override { return "Downlight"; }
    int sortKey() const override { return 10; }
    ItemSize size() const override { return {0.1, 0.1, 0.02}; }
    double defaultPower() const override { return 8.0; }
    bool lights() const override { return true; }
    bool cutsFalseCeiling() const override { return true; }
};

const FixtureKindRegistrar registrar(std::make_unique<Downlight>());

}

}
