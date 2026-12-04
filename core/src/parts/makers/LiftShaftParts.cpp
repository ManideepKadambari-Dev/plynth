#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/StairCores.h"

#include "ClipperInclude.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

namespace {

namespace pg = partgeometry;

constexpr double kDoorFrameWidth = 0.06;  // jambs and head of Plynth's lift door, seen from the front
constexpr double kDoorFrameProud = 0.02;  // how far the frame stands out of each face of the wall
constexpr double kDoorLeafThickness = 0.03;
constexpr double kDoorLeafGap = 0.004;    // the seam where the two leaves meet
constexpr double kDoorLeafInset = 0.04;   // from the landing face of the wall to the middle of the leaves

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// The outline of a core pushed out (delta above 0) or in (below 0), the largest piece, as plan points.
std::vector<Vec2> offsetOutline(const StairCore& core, double delta)
{
    Clipper2Lib::PathD path;
    for (const PlanXY& p : core.outline) path.emplace_back(p.x, p.y);
    const Clipper2Lib::PathsD result = Clipper2Lib::InflatePaths(Clipper2Lib::PathsD{path}, delta, Clipper2Lib::JoinType::Miter,
                                                                 Clipper2Lib::EndType::Polygon, 10.0, 6);
    std::vector<Vec2> best;
    double bestArea = 0.0;
    for (const Clipper2Lib::PathD& piece : result) {
        std::vector<Vec2> points;
        for (const Clipper2Lib::PointD& p : piece) points.push_back({p.x, p.y});
        const double area = std::fabs(signedArea(points));
        if (points.size() >= 3 && area > bestArea) {
            bestArea = area;
            best = std::move(points);
        }
    }
    return best;
}

// A plan ring as a world ring running anticlockwise.
std::vector<Vec2> worldRing(const std::vector<Vec2>& plan)
{
    return pg::anticlockwise(pg::worldRingOf(plan));
}

// The same ring running clockwise, as a hole.
std::vector<Vec2> worldHole(const std::vector<Vec2>& plan)
{
    std::vector<Vec2> ring = worldRing(plan);
    std::reverse(ring.begin(), ring.end());
    return ring;
}

// The turn about Z, in radians, of an asset box whose own x runs along the world direction along and whose front
// (its own -y) faces the world direction out.
double boxTurn(Vec2 along, Vec2 out)
{
    if (along.y * out.x - along.x * out.y < 0.0) along = {-along.x, -along.y};
    return std::atan2(along.y, along.x);
}

// Collision pieces for a polygon from bottom to top.
void addCollision(BuildPart& part, const WorldPolygon& polygon, double bottom, double top)
{
    for (std::vector<Vec2>& piece : convexPieces(polygon)) part.collision.push_back({std::move(piece), bottom, top});
}

// Makes the pit, overrun, car and doors of every lift that runs through a floor.
class LiftShaftParts final : public PartMaker {
public:
    std::string_view id() const override { return "lift_shafts"; }
    int order() const override { return 26; }
    std::vector<std::string> kinds() const override { return {"lift_shaft"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override
    {
        for (const StairCore& core : project.plan.stairCores) {
            if (core.kind == CoreKind::Lift) return true;
        }
        return false;
    }

    // One part for each lift built on this floor.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const Plan& plan = input.project->plan;
        for (const StairCore& core : plan.stairCores) {
            if (core.kind != CoreKind::Lift) continue;
            const auto range = stairCoreRange(plan, core);
            if (!range || input.floorIndex < range->first || input.floorIndex > range->second) continue;
            // The build copy has the core's walls on this floor only when the core can be built.
            if (!findWall(*input.floor, core.id + "_" + input.floor->id + "_w0")) continue;
            makeFloor(input, core, *range, out);
        }
        return out;
    }

private:
    // The lift's pieces on one floor of its range.
    static void makeFloor(const PartInput& input, const StairCore& core, std::pair<std::size_t, std::size_t> range,
                          PartOutput& out)
    {
        const Project& project = *input.project;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        const double level = build.elevation;
        const std::vector<Vec2> outer = offsetOutline(core, core.thickness / 2.0);
        const std::vector<Vec2> shaft = stairCoreShaft(core);
        if (outer.size() < 3 || shaft.size() < 3) return;
        const std::string walls = partSlot(project, Surface::WallInside, core.material).slot;

        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(core.id) + "_Lift";
        part.kind = "lift_shaft";
        part.id = core.id;

        makeDoor(input, core, build, part, out);

        if (input.floorIndex == range.first && core.pitDepth > 0.0) {
            const double floorBottom = level - core.pitDepth - core.thickness;
            const double wallTop = build.slabBelow ? level - *build.slabBelow : level;
            WorldPolygon ring;
            ring.outline = worldRing(outer);
            ring.holes.push_back(worldHole(shaft));
            if (wallTop > floorBottom + 1e-6) part.prisms.push_back({ring.outline, ring.holes, floorBottom, wallTop, walls, std::string()});
            WorldPolygon bottom;
            bottom.outline = worldRing(shaft);
            part.prisms.push_back({bottom.outline, {}, floorBottom, level - core.pitDepth, walls, std::string()});
            addCollision(part, bottom, floorBottom, level - core.pitDepth);
        }

        if (input.floorIndex == range.first && core.car) makeCar(input, core, level, part, out);

        if (input.floorIndex == range.second && core.overrun > 0.0) {
            const double ceiling = level + floor.ceilingHeight;
            const double start = build.slab.polygons.empty() ? ceiling : std::max(ceiling, build.slab.top);
            const double top = ceiling + core.overrun;
            const double lid = std::max(top, start);
            WorldPolygon ring;
            ring.outline = worldRing(outer);
            ring.holes.push_back(worldHole(shaft));
            if (top > start + 1e-6) {
                part.prisms.push_back({ring.outline, ring.holes, start, top, walls, std::string()});
                addCollision(part, ring, start, top);
            }
            WorldPolygon cover;
            cover.outline = worldRing(outer);
            part.prisms.push_back({cover.outline, {}, lid, lid + kLiftLidThickness, walls, std::string()});
            addCollision(part, cover, lid, lid + kLiftLidThickness);
            PartPrism cutter{cover.outline, {}, start, lid + kLiftLidThickness, std::string(), std::string()};
            for (const RoofBuild& roof : build.roofs) out.roofCuts.push_back({floor.id, roof.index, cutter});
        }

        if (!part.prisms.empty()) out.parts.push_back(std::move(part));
    }

    // Plynth's door in the lift's opening on this floor, or the lift door asset in its place.
    static void makeDoor(const PartInput& input, const StairCore& core, const FloorBuild& build, BuildPart& part, PartOutput& out)
    {
        const Id doorId = core.id + "_" + input.floor->id + "_d";
        const auto found = std::find_if(build.openings.begin(), build.openings.end(), [&](const OpeningBuild& o) { return o.id == doorId; });
        if (found == build.openings.end()) return;
        const OpeningBuild& door = *found;
        const double level = build.elevation + door.sill;
        const double side = door.swing == WallSide::Right ? 1.0 : -1.0; // toward the landing
        const Vec2 outward{door.right.x * side, door.right.y * side};
        const double halfWidth = door.width / 2.0;
        const double halfThick = door.thickness / 2.0;
        // A box of the door's own frame (u along, w across toward the landing) as a world ring.
        const auto box = [&](double u0, double u1, double w0, double w1) {
            std::vector<Vec2> ring;
            for (const auto& [u, w] : {std::pair{u0, w0}, std::pair{u1, w0}, std::pair{u1, w1}, std::pair{u0, w1}}) {
                ring.push_back({door.centre.x + door.tangent.x * u + outward.x * w, door.centre.y + door.tangent.y * u + outward.y * w});
            }
            return pg::anticlockwise(ring);
        };
        part.collision.push_back({box(-halfWidth, halfWidth, -halfThick, halfThick), level, level + door.height});

        if (core.liftDoorAsset) {
            PartAssetTarget target;
            target.base = {door.centre.x, door.centre.y, level};
            target.rotationZ = boxTurn(door.tangent, outward);
            target.width = door.width;
            target.depth = door.thickness;
            target.height = door.height;
            PartAssetFitResult fit =
                fitPartAsset(input, core.id, "lift_shaft", "lift_door", core.liftDoorAsset, PartAssetFit::Box, {target});
            for (BuildProblem& p : fit.problems) out.problems.push_back(std::move(p));
            if (!fit.usePlynthPart) {
                for (PartAssetPlacement& p : fit.placements) out.assets.push_back(std::move(p));
                return;
            }
        }
        const std::string frame = partSlot(*input.project, Surface::Frame, std::nullopt).slot;
        const std::string leaf = partSlot("Lift_Door", "Handle", std::nullopt).slot;
        const double f = std::min(kDoorFrameWidth, door.width / 4.0);
        const double reach = halfThick + kDoorFrameProud;
        const double top = level + door.height;
        part.prisms.push_back({box(-halfWidth, -halfWidth + f, -reach, reach), {}, level, top, frame, std::string()});
        part.prisms.push_back({box(halfWidth - f, halfWidth, -reach, reach), {}, level, top, frame, std::string()});
        part.prisms.push_back({box(-halfWidth + f, halfWidth - f, -reach, reach), {}, top - f, top, frame, std::string()});
        const double middle = std::max(0.0, halfThick - kDoorLeafInset);
        const double w0 = middle - kDoorLeafThickness / 2.0;
        const double w1 = middle + kDoorLeafThickness / 2.0;
        part.prisms.push_back({box(-halfWidth + f, -kDoorLeafGap / 2.0, w0, w1), {}, level, top - f, leaf, std::string()});
        part.prisms.push_back({box(kDoorLeafGap / 2.0, halfWidth - f, w0, w1), {}, level, top - f, leaf, std::string()});
    }

    // Plynth's car at the lowest floor, or the car asset in its place.
    static void makeCar(const PartInput& input, const StairCore& core, double level, BuildPart& part, PartOutput& out)
    {
        const std::vector<Vec2> inside = offsetOutline(core, -(core.thickness / 2.0 + kLiftCarGap));
        if (inside.size() < 3) return;
        const double height = std::min(core.doorHeight + kLiftCarHeadroom, input.floor->ceilingHeight - kLiftCarGap);
        if (height <= 0.0) return;

        if (core.carAsset) {
            // The box of the car turned with the door's edge, its front toward the door.
            const std::size_t n = core.outline.size();
            const std::size_t edge = static_cast<std::size_t>(std::clamp(core.doorEdge, 0, static_cast<int>(n) - 1));
            const Vec2 a{core.outline[edge].x, core.outline[edge].y};
            const Vec2 b{core.outline[(edge + 1) % n].x, core.outline[(edge + 1) % n].y};
            const double length = distance(a, b);
            if (length < 1e-9) return;
            const Vec2 t{(b.x - a.x) / length, (b.y - a.y) / length};
            Vec2 toDoor = rightOf(t);
            std::vector<Vec2> ring;
            for (const PlanXY& p : core.outline) ring.push_back({p.x, p.y});
            const Vec2 probe{(a.x + b.x) / 2.0 + toDoor.x * 0.1, (a.y + b.y) / 2.0 + toDoor.y * 0.1};
            if (insidePolygon(probe, ring)) toDoor = {-toDoor.x, -toDoor.y};
            double lowT = std::numeric_limits<double>::max(), highT = -lowT, lowN = lowT, highN = -lowT;
            for (const Vec2& p : inside) {
                const double alongT = p.x * t.x + p.y * t.y;
                const double alongN = p.x * toDoor.x + p.y * toDoor.y;
                lowT = std::min(lowT, alongT);
                highT = std::max(highT, alongT);
                lowN = std::min(lowN, alongN);
                highN = std::max(highN, alongN);
            }
            const double midT = (lowT + highT) / 2.0;
            const double midN = (lowN + highN) / 2.0;
            const Vec2 centre = planToWorld({t.x * midT + toDoor.x * midN, t.y * midT + toDoor.y * midN});
            PartAssetTarget target;
            target.base = {centre.x, centre.y, level};
            target.rotationZ = boxTurn(planToWorld(t), planToWorld(toDoor));
            target.width = highT - lowT;
            target.depth = highN - lowN;
            target.height = height;
            PartAssetFitResult fit = fitPartAsset(input, core.id, "lift_shaft", "car", core.carAsset, PartAssetFit::Box, {target});
            for (BuildProblem& p : fit.problems) out.problems.push_back(std::move(p));
            if (!fit.usePlynthPart) {
                for (PartAssetPlacement& p : fit.placements) out.assets.push_back(std::move(p));
                return;
            }
        }
        WorldPolygon car;
        car.outline = worldRing(inside);
        part.prisms.push_back({car.outline, {}, level, level + height, partSlot("Lift_Car", "Frame", std::nullopt).slot, std::string()});
        addCollision(part, car, level, level + height);
    }
};

const PartMakerRegistrar registrar(std::make_unique<LiftShaftParts>());

}

}
