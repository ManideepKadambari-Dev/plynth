#include "plynth/core/Awnings.h"

#include <algorithm>
#include <memory>

namespace plynth {

namespace {

constexpr double kRail = 0.04;

// A closed box of cloth: flat top at the height, a vertical front as deep as the valance plus 0.3 metres, and
// plates at both ends. A rail runs along the wall at the top.
class BoxAwningStyle final : public AwningStyle {
public:
    std::string_view id() const override { return "box"; }
    std::string_view name() const override { return "Box"; }

    std::vector<AwningPiece> pieces(const Awning& a) const override
    {
        const double depth = 0.3 + a.valance;
        std::vector<AwningPiece> out;
        out.push_back({{{0.0, a.height - depth}, {a.projection, a.height - depth}, {a.projection, a.height}, {0.0, a.height}},
                       AwningSurface::Fabric, false});
        out.push_back({{{0.0, a.height}, {kRail, a.height}, {kRail, a.height + kRail}, {0.0, a.height + kRail}},
                       AwningSurface::Frame, false});
        const double plate = std::min(kRail, a.projection / 2.0);
        out.push_back({{{0.0, a.height - depth - plate}, {a.projection, a.height - depth - plate}, {a.projection, a.height - depth},
                        {0.0, a.height - depth}},
                       AwningSurface::Frame, true});
        return out;
    }
};

const AwningStyleRegistrar registrar(std::make_unique<BoxAwningStyle>());

}

}
