#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Site.h"

#include "parts/FoundationBand.h"
#include "parts/PartRings.h"

namespace plynth {

namespace {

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
        const std::vector<RingPiece> pieces = parts::piecesOf(parts::foundationBandPaths(plan.foundation, floor, level, &input.project->settings.trim));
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
