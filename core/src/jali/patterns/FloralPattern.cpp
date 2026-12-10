#include "plynth/core/JaliPatterns.h"

#include <memory>

namespace plynth {

namespace {

// Six petal flowers in staggered rows.
class FloralPattern final : public JaliPattern {
public:
    std::string_view id() const override { return "floral"; }
    std::string_view name() const override { return "Floral"; }
    std::string_view description() const override { return "Six petal flowers in staggered rows."; }
};

const JaliPatternRegistrar registrar(std::make_unique<FloralPattern>());

}

}
