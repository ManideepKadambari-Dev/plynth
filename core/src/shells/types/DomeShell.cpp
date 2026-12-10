#include "plynth/core/Shells.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

// A half ellipse turned round the centre.
class DomeShell final : public ShellType {
public:
    std::string_view id() const override { return "dome"; }
    std::string_view name() const override { return "Dome"; }
    std::string_view description() const override { return "A half ellipse turned round the middle, steep at the foot and flat at the top."; }
    int sortKey() const override { return 10; }
    double profile(double t) const override { return std::sqrt(std::max(0.0, 1.0 - t * t)); }
};

const ShellTypeRegistrar registrar(std::make_unique<DomeShell>());

}

}
