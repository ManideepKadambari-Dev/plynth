#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/CurtainWalls.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/WallGeometry.h"

#include "PlanRingClean.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plynth {

namespace {

namespace pg = partgeometry;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// a plus b times s.
Vec2 plus(Vec2 a, Vec2 b, double s)
{
    return {a.x + b.x * s, a.y + b.y * s};
}

// The unit direction from a to b; zero when they are the same place.
Vec2 unitFrom(Vec2 a, Vec2 b)
{
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1e-12) return {};
    return {(b.x - a.x) / length, (b.y - a.y) / length};
}

// A box on the plan along the segment from a to b, from shift - half to shift + half across it toward n, as a world
// ring running anticlockwise.
std::vector<Vec2> boxRing(Vec2 a, Vec2 b, Vec2 n, double shift, double half)
{
    std::vector<Vec2> world;
    for (const Vec2& p : {plus(a, n, shift - half), plus(b, n, shift - half), plus(b, n, shift + half), plus(a, n, shift + half)}) {
        world.push_back(planToWorld(p));
    }
    return pg::anticlockwise(world);
}

// Calls f with each straight piece of the curve from u0 to u1 and its right side on the plan.
void forPieces(const WallCurve& curve, double u0, double u1, const std::function<void(Vec2, Vec2, Vec2)>& f)
{
    const std::vector<Vec2> points = curvePoints(curve, u0, u1);
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        if (distance(points[i], points[i + 1]) < 1e-9) continue;
        f(points[i], points[i + 1], rightOf(unitFrom(points[i], points[i + 1])));
    }
}

// Whether a world point lies on the floor of a room of the floor.
bool inRoom(const FloorBuild& build, Vec2 p)
{
    for (const RoomBuild& room : build.rooms) {
        for (const WorldPolygon& poly : room.polygons) {
            if (!insidePolygon(p, poly.outline)) continue;
            bool inHole = false;
            for (const auto& hole : poly.holes) inHole = inHole || insidePolygon(p, hole);
            if (!inHole) return true;
        }
    }
    return false;
}

// Which side of the wall looks into no room: 1 the right, -1 the left, 0 when both look into rooms. A wall with no
// room on either side counts its right side as outside.
int outsideSide(const FloorBuild& build, const Wall& wall, const WallCurve& curve)
{
    const double middle = curve.length / 2.0;
    const Vec2 p = pointAlong(curve, middle);
    const Vec2 n = rightOf(tangentAlong(curve, middle));
    const double reach = wall.thickness / 2.0 + kBuildFaceProbe;
    const bool right = inRoom(build, planToWorld(plus(p, n, reach)));
    const bool left = inRoom(build, planToWorld(plus(p, n, -reach)));
    if (right && left) return 0;
    return right ? -1 : 1;
}

// The turn about Z, in radians, of an asset box whose own x runs along the world direction along and whose front
// (its own -y) faces the world direction out, when out is given.
double boxTurn(Vec2 along, Vec2 out, bool hasOut)
{
    if (hasOut && along.y * out.x - along.x * out.y < 0.0) along = {-along.x, -along.y};
    return std::atan2(along.y, along.x);
}

// Makes one part for each curtain wall of a floor: sill, head, mullions, transoms, glass and spandrel.
class CurtainWallParts final : public PartMaker {
public:
    std::string_view id() const override { return "curtain_walls"; }
    int order() const override { return 12; }
    std::vector<std::string> kinds() const override { return {"curtain_wall"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Wall& wall : floor.walls) {
                if (wall.kind == WallKind::Curtain) return true;
            }
        }
        return false;
    }

    // One part for each curtain wall whose curve is valid.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        for (const Wall& wall : floor.walls) {
            if (wall.kind != WallKind::Curtain) continue;
            const WallCurve curve = wallCurve(floor, wall);
            if (!curve.valid) continue;
            makeWall(input, floor, build, wall, curve, out);
        }
        return out;
    }

private:
    // The part of one curtain wall, and its asset placements.
    static void makeWall(const PartInput& input, const Floor& floor, const FloorBuild& build, const Wall& wall,
                         const WallCurve& curve, PartOutput& out)
    {
        const Project& project = *input.project;
        const CurtainGrid grid = curtainGridOf(wall);
        const double height = wallHeight(floor, wall);
        const double base = build.elevation;
        const double w = grid.mullionWidth;
        const double half = grid.mullionDepth / 2.0;
        const std::vector<CurtainBreak> breaks = curtainBreaks(floor, wall);
        const CurtainLayout layout = curtainLayout(grid, curve.length, height, breaks);
        if (layout.mullions.size() < 2) {
            BuildProblem p;
            p.code = "curtain_wall_too_small";
            p.severity = BuildSeverity::Warning;
            p.message = "Curtain wall " + wall.id + " is too short or too low for its mullions, so it is left out.";
            p.floor = floor.id;
            p.object = wall.id;
            out.problems.push_back(std::move(p));
            return;
        }
        const std::string frame = partSlot(project, Surface::Frame, grid.frameMaterial).slot;
        const std::string glass = partSlot(project, Surface::Glass, grid.glassMaterial).slot;
        const int outside = outsideSide(build, wall, curve);
        const std::string object = plain(floor.id) + "_" + plain(wall.id) + "_Curtain";

        BuildPart part;
        part.object = object;
        part.kind = "curtain_wall";
        part.id = wall.id;
        part.bevel = false; // the glass is thinner than the build's bevel
        part.uv = PartUv::World;

        // The sill and the head across the whole band; the sill leaves the doorways open for their thresholds.
        Clipper2Lib::PathsD band;
        for (const std::vector<Vec2>& ring : wallOutline(floor, wall)) {
            if (ring.size() >= 3) band.push_back(pg::pathOf(pg::anticlockwise(pg::worldRingOf(ring))));
        }
        Clipper2Lib::PathsD doorways;
        for (const OpeningBuild& o : build.openings) {
            if (o.wall == wall.id && o.threshold.size() >= 3) doorways.push_back(pg::pathOf(pg::anticlockwise(o.threshold)));
        }
        const Clipper2Lib::PathsD sill = doorways.empty() ? band : clipped(Clipper2Lib::ClipType::Difference, band, doorways);
        for (const WorldPolygon& piece : pg::polygonsOf(sill)) {
            part.prisms.push_back({piece.outline, piece.holes, base, base + w, frame, std::string()});
        }
        for (const WorldPolygon& piece : pg::polygonsOf(band)) {
            part.prisms.push_back({piece.outline, piece.holes, base + height - w, base + height, frame, std::string()});
        }

        // The mullions, unless an asset replaces them.
        bool plynthMullions = true;
        if (grid.mullionAsset) {
            std::vector<PartAssetTarget> targets;
            for (double u : layout.mullions) {
                const Vec2 p = pointAlong(curve, u);
                const Vec2 t = tangentAlong(curve, u);
                const Vec2 at = planToWorld(p);
                PartAssetTarget target;
                target.base = {at.x, at.y, base + w};
                target.rotationZ = boxTurn(planToWorld(t), planToWorld(plus({}, rightOf(t), outside)), outside != 0);
                target.width = w;
                target.depth = grid.mullionDepth;
                target.height = height - 2.0 * w;
                targets.push_back(target);
            }
            PartAssetFitResult fit = fitPartAsset(input, wall.id, "curtain_wall", "mullion", grid.mullionAsset, PartAssetFit::Run, targets);
            take(fit, out, plynthMullions);
        }
        if (plynthMullions) {
            for (double u : layout.mullions) {
                const Vec2 p = pointAlong(curve, u);
                const Vec2 t = tangentAlong(curve, u);
                const std::vector<Vec2> ring = boxRing(plus(p, t, -w / 2.0), plus(p, t, w / 2.0), rightOf(t), 0.0, half);
                part.prisms.push_back({ring, {}, base + w, base + height - w, frame, std::string()});
            }
        }

        // The transoms, following a curved wall piece by piece.
        for (const CurtainBar& bar : layout.transoms) {
            forPieces(curve, bar.u0, bar.u1, [&](Vec2 a, Vec2 b, Vec2 n) {
                part.prisms.push_back({boxRing(a, b, n, 0.0, half), {}, base + bar.v - w / 2.0, base + bar.v + w / 2.0, frame, std::string()});
            });
        }

        // The glass, unless an asset replaces the panels.
        bool plynthGlass = true;
        if (grid.panelAsset) {
            std::vector<PartAssetTarget> targets;
            for (const CurtainCell& cell : layout.cells) {
                const Vec2 a = pointAlong(curve, cell.u0);
                const Vec2 b = pointAlong(curve, cell.u1);
                const Vec2 t = unitFrom(a, b);
                const Vec2 mid = planToWorld({(a.x + b.x) / 2.0, (a.y + b.y) / 2.0});
                PartAssetTarget target;
                target.base = {mid.x, mid.y, base + cell.v0};
                target.rotationZ = boxTurn(planToWorld(t), planToWorld(plus({}, rightOf(t), outside)), outside != 0);
                target.width = distance(a, b);
                target.depth = kCurtainGlassThickness;
                target.height = cell.v1 - cell.v0;
                targets.push_back(target);
            }
            PartAssetFitResult fit = fitPartAsset(input, wall.id, "curtain_wall", "panel", grid.panelAsset, PartAssetFit::Panel, targets);
            take(fit, out, plynthGlass);
        }
        if (plynthGlass) {
            for (const CurtainCell& cell : layout.cells) {
                forPieces(curve, cell.u0, cell.u1, [&](Vec2 a, Vec2 b, Vec2 n) {
                    part.prisms.push_back({boxRing(a, b, n, 0.0, kCurtainGlassThickness / 2.0), {}, base + cell.v0, base + cell.v1, glass,
                                           std::string()});
                });
            }
        }

        // The spandrel over the slab edge, on the outside face, reaching past the ends to cover the slab's corners.
        if (outside != 0 && !build.slab.polygons.empty() && build.slab.top > build.slab.bottom + 1e-6) {
            std::vector<Vec2> line = curvePoints(curve, 0.0, curve.length);
            if (line.size() >= 2) {
                const double reach = wall.thickness / 2.0 + kSpandrelThickness;
                line.front() = plus(line.front(), unitFrom(line[1], line[0]), reach);
                line.back() = plus(line.back(), unitFrom(line[line.size() - 2], line.back()), reach);
                const double shift = outside * (wall.thickness / 2.0 + kSpandrelThickness / 2.0);
                for (std::size_t i = 0; i + 1 < line.size(); ++i) {
                    const Vec2 n = rightOf(unitFrom(line[i], line[i + 1]));
                    part.prisms.push_back({boxRing(line[i], line[i + 1], n, shift, kSpandrelThickness / 2.0), {}, build.slab.bottom,
                                           build.slab.top, frame, std::string()});
                }
            }
        }

        // Collision over the band from the foot to the top, leaving doorways open up to their heads.
        std::vector<std::pair<double, double>> doors;
        for (const CurtainBreak& b : breaks) {
            if (b.v0 <= 1e-6) doors.emplace_back(std::max(0.0, b.u0), std::min(curve.length, b.u1));
        }
        std::sort(doors.begin(), doors.end());
        const double thick = wall.thickness / 2.0;
        const auto block = [&](double u0, double u1, double bottom) {
            if (u1 - u0 < 1e-6 || bottom >= base + height - 1e-6) return;
            forPieces(curve, u0, u1, [&](Vec2 a, Vec2 b, Vec2 n) {
                part.collision.push_back({boxRing(a, b, n, 0.0, thick), bottom, base + height});
            });
        };
        double from = 0.0;
        for (const auto& [u0, u1] : doors) {
            block(from, u0, base);
            double head = base + height;
            for (const CurtainBreak& b : breaks) {
                if (b.v0 <= 1e-6 && std::abs(b.u0 - u0) < 1e-9) head = base + b.v1;
            }
            block(u0, u1, head);
            from = std::max(from, u1);
        }
        block(from, curve.length, base);

        out.parts.push_back(std::move(part));
    }

    // Takes the placements and problems of a fit; plynth stays true when Plynth's own pieces are still wanted.
    static void take(PartAssetFitResult& fit, PartOutput& out, bool& plynth)
    {
        for (BuildProblem& p : fit.problems) out.problems.push_back(std::move(p));
        plynth = fit.usePlynthPart;
        if (!fit.usePlynthPart) {
            for (PartAssetPlacement& p : fit.placements) out.assets.push_back(std::move(p));
        }
    }
};

const PartMakerRegistrar registrar(std::make_unique<CurtainWallParts>());

}

}
