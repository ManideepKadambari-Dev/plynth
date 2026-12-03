#include "plynth/core/Facade.h"

#include <memory>

namespace plynth {

namespace {

// A glazed shop front: frame, low riser, mullions, a transom when tall and glass between them.
class ShopFrontFill final : public OpeningFill {
public:
    std::string_view id() const override { return "shop_front"; }
    std::string_view name() const override { return "Shop front"; }
    bool fits(OpeningType type) const override { return type == OpeningType::Window; }
};

const OpeningFillRegistrar registrar(std::make_unique<ShopFrontFill>());

}

}
