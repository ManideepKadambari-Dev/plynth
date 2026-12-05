#include "plynth/core/LogWalls.h"

#include <memory>

namespace plynth {

namespace {

// Saddle notch: the logs cross at the corner and stick out past it.
class SaddleNotch final : public LogNotch {
public:
    std::string_view id() const override { return "saddle"; }
    std::string_view name() const override { return "Saddle"; }
    int sortKey() const override { return 10; }
};

const LogNotchRegistrar registrar(std::make_unique<SaddleNotch>());

}

}
