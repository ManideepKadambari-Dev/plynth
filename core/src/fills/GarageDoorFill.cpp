#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A sectional door: horizontal panels in a frame, closed, with a glazed top panel when wide enough.
class GarageDoorFill final : public OpeningFill {
public:
    std::string_view id() const override { return "garage_door"; }
    std::string_view name() const override { return "Sectional door"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Door; }
};

const OpeningFillRegistrar registrar(std::make_unique<GarageDoorFill>());

}

}
