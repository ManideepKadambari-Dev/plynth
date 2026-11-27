#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// Floor to ceiling glass in a slim frame; two meeting at a corner leave the corner post out.
class GlassWallFill final : public OpeningFill {
public:
    std::string_view id() const override { return "glass_wall"; }
    std::string_view name() const override { return "Glass wall"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Window; }
    bool cornerGlass() const override { return true; }
};

const OpeningFillRegistrar registrar(std::make_unique<GlassWallFill>());

}

}
