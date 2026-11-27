#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A window of one pane that does not open.
class FixedWindowFill final : public OpeningFill {
public:
    std::string_view id() const override { return "fixed_window"; }
    std::string_view name() const override { return "Fixed window"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Window; }
};

const OpeningFillRegistrar registrar(std::make_unique<FixedWindowFill>());

}

}
