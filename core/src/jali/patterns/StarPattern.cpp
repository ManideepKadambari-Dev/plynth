#include "plynth/core/JaliPatterns.h"

#include <memory>

namespace plynth {

namespace {

// Eight pointed stars on a grid with small diamonds in the gaps.
class StarPattern final : public JaliPattern {
public:
    std::string_view id() const override { return "star"; }
    std::string_view name() const override { return "Star"; }
    std::string_view description() const override { return "Eight pointed stars on a grid with small diamonds in the gaps."; }
};

const JaliPatternRegistrar registrar(std::make_unique<StarPattern>());

}

}
