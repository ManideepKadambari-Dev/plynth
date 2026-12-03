#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A door of two leaves that meet in the middle, closed.
class DoubleDoorFill final : public OpeningFill {
public:
    std::string_view id() const override { return "double_door"; }
    std::string_view name() const override { return "Double door"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Door; }
};

const OpeningFillRegistrar registrar(std::make_unique<DoubleDoorFill>());

}

}
