#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A window boarded up with rough planks across its frame, as the shack interior style puts on.
class BoardedFill final : public OpeningFill {
public:
    std::string_view id() const override { return "boarded"; }
    std::string_view name() const override { return "Boarded up"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Window; }
};

const OpeningFillRegistrar registrar(std::make_unique<BoardedFill>());

}

}
