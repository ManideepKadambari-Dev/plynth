#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A folding door: narrow glazed panels in a row, hinged together, closed.
class BifoldDoorFill final : public OpeningFill {
public:
    std::string_view id() const override { return "bifold_door"; }
    std::string_view name() const override { return "Folding door"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Door; }
};

const OpeningFillRegistrar registrar(std::make_unique<BifoldDoorFill>());

}

}
