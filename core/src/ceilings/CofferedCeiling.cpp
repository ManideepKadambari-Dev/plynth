#include "plynth/core/FalseCeilings.h"

#include <memory>

namespace plynth {

namespace {

// A lower band along the walls and a raised middle split into square recesses by ribs.
class CofferedCeiling final : public FalseCeilingStyle {
public:
    std::string_view id() const override { return "coffered"; }
    std::string_view name() const override { return "Coffered"; }
    int sortKey() const override { return 40; }
    bool usesBorder() const override { return true; }
    bool usesStep() const override { return true; }
    bool usesCofferSize() const override { return true; }
};

const FalseCeilingStyleRegistrar registrar(std::make_unique<CofferedCeiling>());

}

}
