#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A square hatch in the ceiling for reaching the space above.
class AccessPanel final : public FixtureKind {
public:
    std::string_view id() const override { return "access_panel"; }
    std::string_view name() const override { return "Access panel"; }
    int sortKey() const override { return 70; }
    ItemSize size() const override { return {0.6, 0.6, 0.01}; }
    bool cutsFalseCeiling() const override { return true; }
};

const FixtureKindRegistrar registrar(std::make_unique<AccessPanel>());

}

}
