#include "plynth/core/FalseCeilings.h"

#include <memory>

namespace plynth {

namespace {

// A lower band along the walls with a hidden light strip behind its edge, lighting the raised middle.
class CoveCeiling final : public FalseCeilingStyle {
public:
    std::string_view id() const override { return "cove"; }
    std::string_view name() const override { return "Cove"; }
    int sortKey() const override { return 30; }
    bool usesBorder() const override { return true; }
    bool usesStep() const override { return true; }
    bool usesCoveLight() const override { return true; }
};

const FalseCeilingStyleRegistrar registrar(std::make_unique<CoveCeiling>());

}

}
