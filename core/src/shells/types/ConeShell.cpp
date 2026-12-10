#include "plynth/core/Shells.h"

namespace plynth {

namespace {

// A straight slope from the foot up to a point.
class ConeShell final : public ShellType {
public:
    std::string_view id() const override { return "cone"; }
    std::string_view name() const override { return "Cone"; }
    std::string_view description() const override { return "A straight slope from the foot up to a point, like a tipi."; }
    int sortKey() const override { return 20; }
    double profile(double t) const override { return 1.0 - t; }
};

const ShellTypeRegistrar registrar(std::make_unique<ConeShell>());

}

}
