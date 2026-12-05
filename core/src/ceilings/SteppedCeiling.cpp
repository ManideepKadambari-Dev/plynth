#include "plynth/core/FalseCeilings.h"

#include <memory>

namespace plynth {

namespace {

// A lower band along the walls and a middle that steps up.
class SteppedCeiling final : public FalseCeilingStyle {
public:
    std::string_view id() const override { return "stepped"; }
    std::string_view name() const override { return "Stepped edge"; }
    int sortKey() const override { return 20; }
    bool usesBorder() const override { return true; }
    bool usesStep() const override { return true; }
};

const FalseCeilingStyleRegistrar registrar(std::make_unique<SteppedCeiling>());

}

}
