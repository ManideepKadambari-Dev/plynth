#include "plynth/core/LogWalls.h"

#include <memory>

namespace plynth {

namespace {

// Dovetail notch: the logs lock at the corner and end flush with the other wall's face.
class DovetailNotch final : public LogNotch {
public:
    std::string_view id() const override { return "dovetail"; }
    std::string_view name() const override { return "Dovetail"; }
    int sortKey() const override { return 20; }
    bool crosses() const override { return false; }
};

const LogNotchRegistrar registrar(std::make_unique<DovetailNotch>());

}

}
