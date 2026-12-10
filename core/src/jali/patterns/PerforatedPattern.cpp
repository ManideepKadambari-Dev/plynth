#include "plynth/core/JaliPatterns.h"

#include <memory>

namespace plynth {

namespace {

// Round holes in staggered rows, as in a perforated sheet.
class PerforatedPattern final : public JaliPattern {
public:
    std::string_view id() const override { return "perforated"; }
    std::string_view name() const override { return "Perforated"; }
    std::string_view description() const override { return "Round holes in staggered rows, as in a perforated sheet."; }
};

const JaliPatternRegistrar registrar(std::make_unique<PerforatedPattern>());

}

}
