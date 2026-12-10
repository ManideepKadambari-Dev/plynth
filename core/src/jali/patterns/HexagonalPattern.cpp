#include "plynth/core/JaliPatterns.h"

#include <memory>

namespace plynth {

namespace {

// A honeycomb of six sided openings.
class HexagonalPattern final : public JaliPattern {
public:
    std::string_view id() const override { return "hexagonal"; }
    std::string_view name() const override { return "Hexagonal"; }
    std::string_view description() const override { return "A honeycomb of six sided openings."; }
};

const JaliPatternRegistrar registrar(std::make_unique<HexagonalPattern>());

}

}
