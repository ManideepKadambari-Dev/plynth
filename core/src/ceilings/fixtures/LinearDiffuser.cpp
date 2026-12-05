#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A long narrow slot grille for air.
class LinearDiffuser final : public FixtureKind {
public:
    std::string_view id() const override { return "linear_diffuser"; }
    std::string_view name() const override { return "Linear diffuser"; }
    int sortKey() const override { return 40; }
    ItemSize size() const override { return {1.2, 0.15, 0.03}; }
    bool cutsFalseCeiling() const override { return true; }
};

const FixtureKindRegistrar registrar(std::make_unique<LinearDiffuser>());

}

}
