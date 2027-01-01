#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Columns.h"
#include "plynth/core/Site.h"

#include "parts/CladdingStrip.h"
#include "parts/FoundationBand.h"
#include "parts/PartRings.h"

namespace plynth {

namespace {

// The strips of cladding that reach from the ground to the top of the band and stand out as far or further. The band is
// left out behind them, or its front and the cladding's lie in one plane and flicker.
Clipper2Lib::PathsD claddingOver(const Foundation& foundation, const Floor& floor)
{
    Clipper2Lib::PathsD out;
    const double step = parts::foundationStep(foundation);
    for (const Wall& wall : floor.walls) {
        if (!isSolidWall(wall) || wall.cladding.empty()) continue;
        const WallCurve curve = wallCurve(floor, wall);
        for (const CladdingZone& zone : wall.cladding) {
            if (zone.bottom > 1e-9 || zone.top < foundation.height - 1e-9 || zone.depth < step - 1e-6) continue;
            Clipper2Lib::PathD strip = parts::claddingStrip(curve, wall, zone, true);
            if (!strip.empty()) out.push_back(std::move(strip));
        }
    }
    return out;
}

// Makes the foundation band round the outer walls of the ground floor.
class FoundationMaker final : public PartMaker {
public:
    std::string_view id() const override { return "foundation"; }
    int order() const override { return 60; }
    std::vector<std::string> kinds() const override { return {"foundation"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // The band, on the ground level floor only.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Plan& plan = input.project->plan;
        const Floor& floor = *input.floor;
        if (!plan.foundation.enabled || plan.floors.empty() || groundLevelFloor(plan).id != floor.id) return out;
        const double level = input.levels && input.floorIndex < input.levels->size() ? (*input.levels)[input.floorIndex] : 0.0;
        Clipper2Lib::PathsD band = parts::foundationBandPaths(plan.foundation, floor, level, &input.project->settings.trim);
        const Clipper2Lib::PathsD covered = claddingOver(plan.foundation, floor);
        if (!covered.empty()) band = clipAndTidy(Clipper2Lib::ClipType::Difference, band, covered);
        const std::vector<RingPiece> pieces = parts::piecesOf(band);
        if (pieces.empty()) return out;

        BuildPart part;
        part.object = "Foundation";
        part.kind = "foundation";
        part.id = "foundation";
        const std::string slot = partSlot(*input.project, Surface::Foundation, plan.foundation.material).slot;
        const double top = level + plan.foundation.height;
        for (const RingPiece& piece : pieces) {
            const WorldPolygon polygon = parts::worldPolygon(piece);
            part.prisms.push_back({polygon.outline, polygon.holes, level, top, slot, std::string()});
            for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), level, top});
        }
        out.parts.push_back(std::move(part));
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<FoundationMaker>());

}

}
