#include "plynth/core/BelowGround.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"

#include "parts/PartAssetBoxes.h"
#include "parts/PartRings.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace plynth {

namespace {

constexpr double kBarWidth = 0.02;      // metres; one bar of a grating
constexpr double kBarPitch = 0.06;      // metres between the middles of two bars
constexpr double kBarThickness = 0.04;  // metres; the grating sits this far down from ground level
constexpr int kMaxBars = 400;           // in one grating; a bigger well gets wider spacing

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Makes the pit floor, retaining walls and grating of every light well of a floor below ground.
class LightWellParts final : public PartMaker {
public:
    std::string_view id() const override { return "light_wells"; }
    int order() const override { return 72; }
    std::vector<std::string> kinds() const override { return {"light_well"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // One part for each light well that is built; a problem for each that is not.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Plan& plan = input.project->plan;
        const Floor& floor = *input.floor;
        if (floor.lightWells.empty()) return out;
        for (const BelowGroundProblem& found : lightWellProblems(plan, floor)) {
            BuildProblem problem;
            problem.code = found.code;
            problem.severity = found.error ? BuildSeverity::Error : BuildSeverity::Warning;
            problem.message = found.message;
            problem.floor = floor.id;
            problem.object = found.object;
            out.problems.push_back(std::move(problem));
        }
        const double level = (*input.levels)[input.floorIndex];
        for (const LightWell* well : builtLightWells(plan, floor)) {
            bool ownGrating = well->grating;
            if (well->grating && well->gratingAsset) {
                ownGrating = partassets::takeFit(fitPartAsset(input, well->id, "light_well", "grating", well->gratingAsset,
                                                              PartAssetFit::Box, {gratingBox(*well)}),
                                                 out);
            }
            BuildPart part = makePart(*input.project, floor, *well, level, ownGrating);
            if (!part.prisms.empty()) out.parts.push_back(std::move(part));
        }
        return out;
    }

private:
    // The box a grating asset fills: the outline's extent on the plan, from the grating's underside up to ground
    // level.
    static PartAssetTarget gratingBox(const LightWell& well)
    {
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const PlanXY& p : well.outline) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        PartAssetTarget box;
        box.base = {(x0 + x1) / 2.0, -(y0 + y1) / 2.0, -kBarThickness};
        box.width = x1 - x0;
        box.depth = y1 - y0;
        box.height = kBarThickness;
        return box;
    }

    // The part of one light well, its grating only when ownGrating.
    static BuildPart makePart(const Project& project, const Floor& floor, const LightWell& well, double level, bool ownGrating)
    {
        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(well.id) + "_LightWell";
        part.kind = "light_well";
        part.id = well.id;
        part.bevel = false;
        const std::string slot = partSlot(project, Surface::Foundation, well.material).slot;
        const double bottom = lightWellBottom(well, level);
        const double slabBottom = bottom - kLightWellFloorThickness;

        const Clipper2Lib::PathsD pit{parts::leftPath(parts::pointsOf(well.outline))};
        const Clipper2Lib::PathsD grown = offsetByTurning(pit, well.wallThickness);
        const std::vector<RingPiece> floorPieces = parts::piecesOf(pit);
        // Where the well meets the house, the house's walls and floor are already there: the pit slab and the
        // retaining walls stop at the house's footprint, wall bands included.
        const Clipper2Lib::PathsD house = parts::pathsOf(floorFootprint(floor));
        Clipper2Lib::PathsD ring = clipAndTidy(Clipper2Lib::ClipType::Difference, grown, pit);
        Clipper2Lib::PathsD slab = pit;
        if (!house.empty()) {
            ring = clipAndTidy(Clipper2Lib::ClipType::Difference, ring, house);
            slab = clipAndTidy(Clipper2Lib::ClipType::Difference, pit, house);
        }
        const std::vector<RingPiece> slabPieces = parts::piecesOf(slab);
        const std::vector<RingPiece> wallPieces = parts::piecesOf(ring);

        for (const RingPiece& piece : slabPieces) {
            const WorldPolygon polygon = parts::worldPolygon(piece);
            part.prisms.push_back({polygon.outline, polygon.holes, slabBottom, bottom, slot, std::string()});
            for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), slabBottom, bottom});
        }
        for (const RingPiece& piece : wallPieces) {
            const WorldPolygon polygon = parts::worldPolygon(piece);
            part.prisms.push_back({polygon.outline, polygon.holes, slabBottom, 0.0, slot, std::string()});
            for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), slabBottom, 0.0});
        }
        if (ownGrating) addGrating(project, well, pit, floorPieces, part);
        return part;
    }

    // Bars across the top of the pit, each cut to the outline, and one collision piece so the grating can be walked on.
    static void addGrating(const Project& project, const LightWell& well, const Clipper2Lib::PathsD& pit,
                           const std::vector<RingPiece>& floorPieces, BuildPart& part)
    {
        const std::string slot = partSlot(project, Surface::Railing, std::nullopt).slot;
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (const PlanXY& p : well.outline) {
            x0 = std::min(x0, p.x);
            x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y);
            y1 = std::max(y1, p.y);
        }
        const double pitch = std::max(kBarPitch, (y1 - y0) / kMaxBars);
        const double half = kBarWidth / 2.0;
        for (double y = y0 + pitch / 2.0; y < y1; y += pitch) {
            const Clipper2Lib::PathsD bar{parts::leftPath({{x0 - 0.1, y - half}, {x1 + 0.1, y - half}, {x1 + 0.1, y + half}, {x0 - 0.1, y + half}})};
            for (const RingPiece& piece : parts::piecesOf(clipAndTidy(Clipper2Lib::ClipType::Intersection, bar, pit))) {
                const WorldPolygon polygon = parts::worldPolygon(piece);
                part.prisms.push_back({polygon.outline, polygon.holes, -kBarThickness, 0.0, slot, std::string()});
            }
        }
        for (const RingPiece& piece : floorPieces) {
            const WorldPolygon polygon = parts::worldPolygon(piece);
            for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), -kBarThickness, 0.0});
        }
    }
};

const PartMakerRegistrar registrar(std::make_unique<LightWellParts>());

}

}
