#include "plynth/core/CeilingFixtures.h"

#include <memory>

namespace plynth {

namespace {

// A round smoke detector fixed to the ceiling.
class SmokeDetector final : public FixtureKind {
public:
    std::string_view id() const override { return "smoke_detector"; }
    std::string_view name() const override { return "Smoke detector"; }
    int sortKey() const override { return 60; }
    ItemSize size() const override { return {0.12, 0.12, 0.05}; }
};

const FixtureKindRegistrar registrar(std::make_unique<SmokeDetector>());

}

}
