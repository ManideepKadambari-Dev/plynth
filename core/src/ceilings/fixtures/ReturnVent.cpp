#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A square grille that draws air back out of the room.
class ReturnVent final : public FixtureKind {
public:
    std::string_view id() const override { return "return_vent"; }
    std::string_view name() const override { return "Return vent"; }
    int sortKey() const override { return 30; }
    ItemSize size() const override { return {0.6, 0.6, 0.03}; }
    bool cutsFalseCeiling() const override { return true; }
};

const FixtureKindRegistrar registrar(std::make_unique<ReturnVent>());

}

}
