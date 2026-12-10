#include "plynth/core/Shells.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

// A half sphere of flat triangles.
class GeodesicShell final : public ShellType {
public:
    std::string_view id() const override { return "geodesic"; }
    std::string_view name() const override { return "Geodesic dome"; }
    std::string_view description() const override { return "A half sphere made of flat triangles."; }
    int sortKey() const override { return 30; }
    double profile(double t) const override { return std::sqrt(std::max(0.0, 1.0 - t * t)); }
};

const ShellTypeRegistrar registrar(std::make_unique<GeodesicShell>());

}

}
