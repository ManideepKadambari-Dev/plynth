#include "plynth/core/Awnings.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace plynth {

namespace {

constexpr double kFabric = 0.02;  // thickness of the cloth
constexpr double kRail = 0.04;    // side of the square rails

// A fabric sheet that falls from the wall to the front edge at the pitch, a hanging valance at the front, a rail
// along the wall and along the front, and a brace under the sheet at both ends.
class SlopedAwningStyle final : public AwningStyle {
public:
    std::string_view id() const override { return "sloped"; }
    std::string_view name() const override { return "Sloped"; }

    std::vector<AwningPiece> pieces(const Awning& a) const override
    {
        const double drop = a.projection * std::tan(a.pitch * std::numbers::pi / 180.0);
        const double top = a.height;
        const double front = a.height - drop;
        std::vector<AwningPiece> out;
        out.push_back({{{0.0, top - kFabric}, {a.projection, front - kFabric}, {a.projection, front}, {0.0, top}},
                       AwningSurface::Fabric, false});
        if (a.valance > 0.0) {
            const double x0 = std::max(0.0, a.projection - kFabric);
            out.push_back({{{x0, front - kFabric - a.valance}, {a.projection, front - kFabric - a.valance},
                            {a.projection, front - kFabric}, {x0, front - kFabric}},
                           AwningSurface::Fabric, false});
        }
        // The rails lie under the sheet, so their tops follow its underside at the pitch.
        const double fall = std::tan(a.pitch * std::numbers::pi / 180.0);
        const auto under = [&](double x) { return top - kFabric - x * fall; };
        out.push_back({{{0.0, under(0.0) - kRail}, {kRail, under(kRail) - kRail}, {kRail, under(kRail)}, {0.0, under(0.0)}},
                       AwningSurface::Frame, false});
        const double rail = std::min(kRail, a.projection / 2.0);
        // With a valance the front rail stops behind it, so their front faces never share a plane.
        const double railEnd = a.valance > 0.0 ? std::max(rail, a.projection - kFabric) : a.projection;
        out.push_back({{{railEnd - rail, under(railEnd - rail) - rail}, {railEnd, under(railEnd) - rail}, {railEnd, under(railEnd)},
                        {railEnd - rail, under(railEnd - rail)}},
                       AwningSurface::Frame, false});
        const double wall = top - kFabric - 0.35 * std::max(drop, 0.2) - 0.1;
        const double tip = front - kFabric - rail;
        const double slope = (tip - wall) / a.projection;
        const double lift = kRail / 2.0;
        out.push_back({{{0.0, wall - lift}, {a.projection - rail, tip - lift - slope * rail}, {a.projection - rail, tip + lift - slope * rail},
                        {0.0, wall + lift}},
                       AwningSurface::Frame, true});
        return out;
    }
};

const AwningStyleRegistrar registrar(std::make_unique<SlopedAwningStyle>());

}

}
