#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A square grille that blows conditioned air into the room.
class SupplyVent final : public FixtureKind {
public:
    std::string_view id() const override { return "supply_vent"; }
    std::string_view name() const override { return "Supply vent"; }
    int sortKey() const override { return 20; }
    ItemSize size() const override { return {0.6, 0.6, 0.03}; }
    bool cutsFalseCeiling() const override { return true; }
};

const FixtureKindRegistrar registrar(std::make_unique<SupplyVent>());

}

}
