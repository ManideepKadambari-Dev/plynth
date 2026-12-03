#include "plynth/core/Awnings.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace plynth {

namespace {

constexpr double kFabric = 0.02;
constexpr double kRail = 0.04;
constexpr int kSteps = 8;

// A quarter dome of cloth: it leaves the wall at the height and curves down to the front, where a valance
// hangs. The pitch is not used. The curve is as deep as the projection, at most one metre. Plates at both ends.
class DomeAwningStyle final : public AwningStyle {
public:
    std::string_view id() const override { return "dome"; }
    std::string_view name() const override { return "Dome"; }

    std::vector<AwningPiece> pieces(const Awning& a) const override
    {
        const double ry = std::min(a.projection, 1.0);
        const double rx = a.projection;
        const double cy = a.height - ry;
        std::vector<std::pair<double, double>> shell;
        for (int k = 0; k <= kSteps; ++k) {
            const double t = std::numbers::pi / 2.0 * k / kSteps;
            shell.push_back({rx * std::sin(t), cy + ry * std::cos(t)});
        }
        const double ix = std::max(rx - kFabric, 0.01);
        const double iy = std::max(ry - kFabric, 0.01);
        for (int k = kSteps; k >= 0; --k) {
            const double t = std::numbers::pi / 2.0 * k / kSteps;
            shell.push_back({ix * std::sin(t), cy + iy * std::cos(t)});
        }
        std::reverse(shell.begin(), shell.end());
        std::vector<AwningPiece> out;
        out.push_back({shell, AwningSurface::Fabric, false});
        if (a.valance > 0.0) {
            const double x0 = std::max(0.0, a.projection - kFabric);
            out.push_back({{{x0, cy - a.valance}, {a.projection, cy - a.valance}, {a.projection, cy}, {x0, cy}},
                           AwningSurface::Fabric, false});
        }
        out.push_back({{{0.0, a.height - kFabric - kRail}, {kRail, a.height - kFabric - kRail}, {kRail, a.height - kFabric},
                        {0.0, a.height - kFabric}},
                       AwningSurface::Frame, false});
        return out;
    }
};

const AwningStyleRegistrar registrar(std::make_unique<DomeAwningStyle>());

}

}
