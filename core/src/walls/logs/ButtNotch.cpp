#include "plynth/core/LogWalls.h"

#include <memory>

namespace plynth {

namespace {

// Butt joint: one wall runs through the corner and the other stops against it.
class ButtNotch final : public LogNotch {
public:
    std::string_view id() const override { return "butt"; }
    std::string_view name() const override { return "Butt"; }
    int sortKey() const override { return 30; }
    bool crosses() const override { return false; }
};

const LogNotchRegistrar registrar(std::make_unique<ButtNotch>());

}

}
