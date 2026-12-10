#include "plynth/core/JaliPatterns.h"

#include <memory>

namespace plynth {

namespace {

// Square openings in rows and columns, like a trellis.
class LatticePattern final : public JaliPattern {
public:
    std::string_view id() const override { return "lattice"; }
    std::string_view name() const override { return "Lattice"; }
    std::string_view description() const override { return "Square openings in rows and columns, like a trellis."; }
};

const JaliPatternRegistrar registrar(std::make_unique<LatticePattern>());

}

}
