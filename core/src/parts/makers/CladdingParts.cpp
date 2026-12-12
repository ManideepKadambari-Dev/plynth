#include "plynth/core/BuildParts.h"
#include "plynth/core/Facade.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <memory>
#include "plynth/core/Columns.h"

namespace plynth {

namespace {

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Says whether a roof of the floor below lies under a cladding zone: a point in the middle of the cladding's depth at
// either end or the middle of the zone lies in one of that floor's roof sections.
bool roofUnder(const Floor& floor, const Wall& wall, const CladdingZone& zone, const std::vector<PlanArea>& roofs)
{
    if (roofs.empty()) return false;
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return false;
    const double side = zone.side == WallSide::Right ? 1.0 : -1.0;
    const double out = wall.thickness / 2.0 + zone.depth / 2.0;
    const double from = std::clamp(zone.start, 0.0, curve.length);
    const double to = std::clamp(zone.end, 0.0, curve.length);
    for (const double f : {0.02, 0.5, 0.98}) {
        const double at = from + (to - from) * f;
        const Vec2 centre = pointAlong(curve, at);
        const Vec2 right = rightOf(tangentAlong(curve, at));
        const Vec2 p{centre.x + right.x * side * out, centre.y + right.y * side * out};
        for (const PlanArea& area : roofs) {
            if (area.outline.size() < 3 || !insidePolygon(p, area.outline)) continue;
            const bool inHole = std::any_of(area.holes.begin(), area.holes.end(),
                                            [&](const std::vector<Vec2>& h) { return h.size() >= 3 && insidePolygon(p, h); });
            if (!inHole) return true;
        }
    }
    return false;
}

// Builds the cladding zones of every wall of a floor as thin parts on the wall faces.
class CladdingParts final : public PartMaker {
public:
    std::string_view id() const override { return "cladding"; }
    int order() const override { return 10; }
    std::vector<std::string> kinds() const override { return {"cladding"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each zone of the floor, cut by the wall's openings, and a warning for each zone cut to fit.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        // The roof of the floor below sits on the slab this floor stands on. Cladding over it starts on top of the
        // roof, so its bottom is not buried in the roof with its face in the roof's underside.
        const std::vector<PlanArea> roofsBelow =
            input.floorIndex > 0 ? roofSectionAreas(input.project->plan, input.floorIndex - 1) : std::vector<PlanArea>{};
        for (const Wall& wall : floor.walls) {
            if (!isSolidWall(wall)) continue;
            for (const CladdingZone& given : wall.cladding) {
                CladdingZone zone = given;
                if (zone.bottom < kRoofThickness && zone.top > kRoofThickness && roofUnder(floor, wall, zone, roofsBelow)) {
                    zone.bottom = kRoofThickness;
                }
                CladdingFaces made = claddingFaces(floor, wall, zone, elevation);
                if (made.cut) {
                    BuildProblem problem;
                    problem.code = "cladding_outside_wall";
                    problem.severity = BuildSeverity::Warning;
                    problem.message = made.faces.empty()
                                          ? "Cladding " + zone.id + " lies off wall " + wall.id + ", so it is left out."
                                          : "Cladding " + zone.id + " reaches past the end or top of wall " + wall.id +
                                                ", so it is cut to fit.";
                    problem.floor = floor.id;
                    problem.object = zone.id;
                    out.problems.push_back(std::move(problem));
                }
                if (made.faces.empty()) continue;
                const std::string slot = partSlot("Cladding", "Wall_Outside", zone.material).slot;
                BuildPart part;
                part.object = plain(floor.id) + "_" + plain(zone.id) + "_Cladding";
                part.kind = "cladding";
                part.id = zone.id;
                part.bevel = false;
                part.uv = PartUv::World;
                part.faces = std::move(made.faces);
                for (PartFace& face : part.faces) face.slot = slot;
                out.parts.push_back(std::move(part));
            }
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<CladdingParts>());

}

}
