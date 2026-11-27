#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A door of two leaves, one sliding in front of the other.
class SlidingDoorFill final : public OpeningFill {
public:
    std::string_view id() const override { return "sliding_door"; }
    std::string_view name() const override { return "Sliding door"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Door; }
};

const OpeningFillRegistrar registrar(std::make_unique<SlidingDoorFill>());

}

}
