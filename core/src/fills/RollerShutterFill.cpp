#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A roll-up shutter: a box at the head, slats down to a bottom bar and guide rails, closed.
class RollerShutterFill final : public OpeningFill {
public:
    std::string_view id() const override { return "roller_shutter"; }
    std::string_view name() const override { return "Roll-up door"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Door; }
};

const OpeningFillRegistrar registrar(std::make_unique<RollerShutterFill>());

}

}
