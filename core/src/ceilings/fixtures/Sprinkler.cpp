#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A small fire sprinkler head hanging below the ceiling.
class Sprinkler final : public FixtureKind {
public:
    std::string_view id() const override { return "sprinkler"; }
    std::string_view name() const override { return "Sprinkler head"; }
    int sortKey() const override { return 50; }
    ItemSize size() const override { return {0.06, 0.06, 0.05}; }
};

const FixtureKindRegistrar registrar(std::make_unique<Sprinkler>());

}

}
