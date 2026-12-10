#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A screen panel with a pattern cut through it (JaliFill in Plan.h), for windows and plain cutouts.
class JaliFill final : public OpeningFill {
public:
    std::string_view id() const override { return "jali"; }
    std::string_view name() const override { return "Jali screen"; }
    bool fits(OpeningType type) const override { return type != OpeningType::Door; }
};

const OpeningFillRegistrar registrar(std::make_unique<JaliFill>());

}

}
