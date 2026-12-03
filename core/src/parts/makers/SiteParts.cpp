#include "plynth/core/BelowGround.h"
#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Decks.h"
#include "plynth/core/Railings.h"
#include "plynth/core/Site.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/Storeys.h"

#include "SiteSupport.h"
#include "parts/FoundationBand.h"
#include "parts/PartRings.h"
#include "railings/RailingPlace.h"
#include "railings/RailingSupport.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace plynth {

namespace {

using parts::leftPath;
using parts::pathsOf;
using parts::piecesOf;
using parts::worldPolygon;

constexpr double kFlatSurface = 1e-4;      // metres; a thinner surface is one face on the ground
constexpr double kCopingHeight = 0.06;     // metres
constexpr double kCopingOverhang = 0.03;   // metres past each face of a boundary wall
constexpr double kGateGap = 0.02;          // metres between a gate leaf and the posts or wall ends
constexpr double kGateMember = 0.05;       // metres; the frame of a gate leaf
constexpr double kGateBar = 0.02;          // metres; the infill bars of a gate leaf
constexpr double kGateBarGap = 0.12;       // metres; the most between two infill bars
constexpr double kGateLift = 0.05;         // metres; a swinging leaf clears the ground by this
constexpr double kTrackHeight = 0.03;      // metres; the rail a sliding leaf runs on
constexpr double kSlideOffset = 0.08;      // metres; a sliding leaf runs beside the line, not on it
constexpr double kBuildingSlack = 0.05;    // metres a boundary may reach into the building before it counts
constexpr double kSampleStep = 0.05;       // metres between the points of a boundary tested against the building

// A boundary wall as a style: a solid wall thickness wide with a coping on top, no posts. It is not registered,
// so it is no railing style.
class BoundaryWallStyle final : public RailingStyle {
public:
    explicit BoundaryWallStyle(double thickness) : thickness_(thickness) {}
    std::string_view id() const override { return "boundary_wall"; }
    std::string_view name() const override { return "Boundary wall"; }
    int sortKey() const override { return 0; }

    // The wall and its coping along one run.
    std::vector<RailingPiece> run(const RailingRunInput& input) const override
    {
        using Role = RailingPiece::Role;
        const double h = input.height;
        return {railing::alongRun(input, Role::Infill, thickness_, 0.0, h - kCopingHeight),
                railing::alongRun(input, Role::Rail, thickness_ + 2.0 * kCopingOverhang, h - kCopingHeight, h)};
    }

private:
    double thickness_;
};

// A problem of the site found before the build starts.
BuildProblem siteProblem(const Id& object, std::string code, BuildSeverity severity, std::string message)
{
    return {std::move(code), severity, std::move(message), Id(), object, std::string(kCheckStep)};
}

// The convex pieces of a polygon as collision from bottom to top.
void addCollision(BuildPart& part, const WorldPolygon& polygon, double bottom, double top)
{
    for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), bottom, top});
}

// A run on the ground between two plan points.
RailingRun groundRun(Vec2 a, Vec2 b)
{
    const Vec2 wa = planToWorld(a);
    const Vec2 wb = planToWorld(b);
    return {{wa.x, wa.y, 0.0}, {wb.x, wb.y, 0.0}};
}

// The runs on the ground through a list of plan points.
std::vector<RailingRun> groundRuns(const std::vector<Vec2>& points)
{
    std::vector<RailingRun> out;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        if (distance(points[i], points[i + 1]) < site::kSamePoint) continue;
        out.push_back(groundRun(points[i], points[i + 1]));
    }
    return out;
}

// The pieces of a gate leaf in its own run's frame: a frame of stiles and rails with bars between, and for a
// sliding leaf the track it runs on.
std::vector<RailingPiece> gatePieces(double width, double top, bool sliding)
{
    using Role = RailingPiece::Role;
    const double v = sliding ? kSlideOffset : 0.0;
    const double half = kGateMember / 2.0;
    const double u0 = kGateGap;
    const double u1 = width - kGateGap;
    const double z0 = sliding ? kTrackHeight : kGateLift;
    const double z1 = top;
    RailingPiece frame;
    frame.role = Role::Rail;
    frame.prisms = {railing::box(u0, u0 + kGateMember, v - half, v + half, z0, z1),
                    railing::box(u1 - kGateMember, u1, v - half, v + half, z0, z1),
                    railing::box(u0 + kGateMember, u1 - kGateMember, v - half, v + half, z1 - kGateMember, z1),
                    railing::box(u0 + kGateMember, u1 - kGateMember, v - half, v + half, z0, z0 + kGateMember)};
    RailingPiece bars;
    bars.role = Role::Infill;
    for (const double u : railing::spreadBetween(u0 + kGateMember, u1 - kGateMember, kGateBarGap)) {
        bars.prisms.push_back(railing::box(u - kGateBar / 2.0, u + kGateBar / 2.0, v - kGateBar / 2.0, v + kGateBar / 2.0,
                                           z0 + kGateMember, z1 - kGateMember));
    }
    std::vector<RailingPiece> out{frame, bars};
    if (sliding) {
        RailingPiece track;
        track.role = Role::Shoe;
        track.prisms = {railing::box(0.0, width, v - half, v + half, 0.0, kTrackHeight)};
        out.push_back(std::move(track));
    }
    return out;
}

// A box on the ground along a run, half wide on each side, from 0 to top, anticlockwise.
CollisionPiece runBox(const RailingRun& run, double half, double top)
{
    const double dx = run.end.x - run.start.x;
    const double dy = run.end.y - run.start.y;
    const double length = std::hypot(dx, dy);
    const Vec2 right = length > 0.0 ? Vec2{dy / length * half, -dx / length * half} : Vec2{0.0, 0.0};
    CollisionPiece box;
    box.outline = {{run.start.x - right.x, run.start.y - right.y},
                   {run.end.x - right.x, run.end.y - right.y},
                   {run.end.x + right.x, run.end.y + right.y},
                   {run.start.x + right.x, run.start.y + right.y}};
    if (signedArea(box.outline) < 0.0) std::reverse(box.outline.begin(), box.outline.end());
    box.bottom = 0.0;
    box.top = top;
    return box;
}

// The ground floor's footprint shrunk by a little, as pieces, for telling whether a boundary crosses it.
std::vector<RingPiece> buildingInside(const Clipper2Lib::PathsD& footprint)
{
    if (footprint.empty()) return {};
    return piecesOf(offsetByTurning(footprint, -kBuildingSlack));
}

// Says whether a plan point lies in one of the pieces.
bool insideAny(Vec2 p, const std::vector<RingPiece>& pieces)
{
    for (const RingPiece& piece : pieces) {
        if (!insidePolygon(p, piece.outline)) continue;
        const bool inHole = std::any_of(piece.holes.begin(), piece.holes.end(),
                                        [&](const std::vector<Vec2>& hole) { return insidePolygon(p, hole); });
        if (!inHole) return true;
    }
    return false;
}

// Says whether any stretch of a boundary's line runs through the pieces.
bool lineCrosses(const BoundaryLine& line, const std::vector<RingPiece>& pieces)
{
    if (pieces.empty() || line.length <= 0.0) return false;
    const double count = std::min(std::ceil(line.length / kSampleStep), 1.0e5);
    for (double k = 0.0; k < count; k += 1.0) {
        if (insideAny(linePointAt(line, (k + 0.5) * line.length / count), pieces)) return true;
    }
    return false;
}

// Grows a box round a plan point.
void widen(double& x0, double& y0, double& x1, double& y1, Vec2 p)
{
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
    x0 = std::min(x0, p.x);
    y0 = std::min(y0, p.y);
    x1 = std::max(x1, p.x);
    y1 = std::max(y1, p.y);
}

// Makes the site round the building: the ground, the surfaces, the fences and walls and their gates.
class SiteMaker final : public PartMaker {
public:
    std::string_view id() const override { return "site"; }
    int order() const override { return 70; }
    std::vector<std::string> kinds() const override { return {"site", "gate"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // Nothing on a floor: the site is made once.
    PartOutput floorParts(const PartInput& input) const override
    {
        (void)input;
        return {};
    }

    // The site's parts.
    PartOutput siteParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.project || input.project->plan.floors.empty()) return out;
        const Project& project = *input.project;
        const Plan& plan = project.plan;
        const Floor& ground = groundLevelFloor(plan);
        const Clipper2Lib::PathsD footprint = pathsOf(floorFootprint(ground));
        // What the building stands on: its footprint and the foundation band, where neither ground nor surface goes.
        Clipper2Lib::PathsD standing = footprint;
        if (plan.foundation.enabled) {
            const Clipper2Lib::PathsD band = parts::foundationBandPaths(plan.foundation, ground, 0.0);
            standing.insert(standing.end(), band.begin(), band.end());
        }

        Clipper2Lib::PathsD surfaceOutlines;
        surfaceParts(project, ground, footprint, standing, out, surfaceOutlines);
        const std::vector<RingPiece> inside = buildingInside(footprint);
        for (const SiteBoundary& boundary : plan.site.boundaries) boundaryParts(project, ground, boundary, inside, out);
        if (plan.site.ground.enabled) groundPart(project, ground, standing, surfaceOutlines, out);
        return out;
    }

private:
    // One part per site surface, cut back where the building or a later surface stands. Only a reach into the
    // footprint itself is a warning. Adds the outline of every surface that is built to outlines.
    static void surfaceParts(const Project& project, const Floor& ground, const Clipper2Lib::PathsD& footprint,
                             const Clipper2Lib::PathsD& standing, PartOutput& out, Clipper2Lib::PathsD& outlines)
    {
        const std::vector<SiteSurface>& surfaces = project.plan.site.surfaces;
        std::vector<std::optional<Clipper2Lib::PathD>> paths(surfaces.size());
        for (std::size_t i = 0; i < surfaces.size(); ++i) {
            const std::vector<Vec2> points = parts::pointsOf(surfaces[i].outline);
            if (!parts::simpleOutline(points)) {
                out.problems.push_back(siteProblem(surfaces[i].id, "site_outline_invalid", BuildSeverity::Error,
                                                   "Site surface " + surfaces[i].id +
                                                       " has an outline that crosses itself or has no area, so it is left out."));
                continue;
            }
            paths[i] = leftPath(detail::withoutRepeats(points));
        }
        for (std::size_t i = 0; i < surfaces.size(); ++i) {
            if (!paths[i]) continue;
            const SiteSurface& surface = surfaces[i];
            const Clipper2Lib::PathsD subject{*paths[i]};
            Clipper2Lib::PathsD cutters = standing;
            for (std::size_t j = i + 1; j < surfaces.size(); ++j) {
                if (paths[j]) cutters.push_back(*paths[j]);
            }
            if (!footprint.empty() && parts::areaOf(clipped(Clipper2Lib::ClipType::Intersection, subject, footprint)) > 1e-6) {
                out.problems.push_back(siteProblem(surface.id, "site_overlaps_building", BuildSeverity::Warning,
                                                   "Site surface " + surface.id + " reaches under the building on " + ground.name +
                                                       ", so that part is left out."));
            }
            const std::vector<RingPiece> pieces = piecesOf(clipAndTidy(Clipper2Lib::ClipType::Difference, subject, cutters));
            if (pieces.empty()) {
                out.problems.push_back(siteProblem(surface.id, "site_outline_invalid", BuildSeverity::Error,
                                                   "Site surface " + surface.id +
                                                       " lies wholly under the building or later surfaces, so it is left out."));
                continue;
            }
            outlines.push_back(*paths[i]);
            out.parts.push_back(surfacePart(project, surface, pieces));
        }
    }

    // The part of one surface from the pieces of its outline that are left.
    static BuildPart surfacePart(const Project& project, const SiteSurface& surface, const std::vector<RingPiece>& pieces)
    {
        BuildPart part;
        part.object = surface.id + "_Surface";
        part.kind = "site";
        part.id = surface.id;
        const Surface look = surface.kind == SiteSurfaceKind::Lawn ? Surface::Ground : Surface::Paving;
        const std::string slot = partSlot(project, look, surface.material).slot;
        const bool flat = surface.thickness < kFlatSurface;
        part.bevel = !flat;
        for (const RingPiece& piece : pieces) {
            const WorldPolygon polygon = worldPolygon(piece);
            if (flat) part.faces.push_back(parts::flatFace(polygon, 0.0, slot));
            else part.prisms.push_back({polygon.outline, polygon.holes, 0.0, surface.thickness, slot, std::string()});
            addCollision(part, polygon, -kGroundDepth, std::max(0.0, surface.thickness));
        }
        return part;
    }

    // The fence or wall of one boundary with the gates left open, and one part per gate.
    static void boundaryParts(const Project& project, const Floor& ground, const SiteBoundary& boundary,
                              const std::vector<RingPiece>& inside, PartOutput& out)
    {
        const bool wall = boundary.kind == BoundaryKind::Wall;
        const std::string word = wall ? "Boundary wall " : "Fence ";
        const BoundaryLayout layout = boundaryLayout(boundary);
        const BoundaryLine& line = layout.line;
        if (line.starts.empty() || line.length <= 0.0) {
            out.problems.push_back(siteProblem(boundary.id, "site_outline_invalid", BuildSeverity::Error,
                                               word + boundary.id + " has no length, so it is left out."));
            return;
        }
        const RailingStyle* style = nullptr;
        if (!wall) {
            style = findRailingStyle(boundary.style);
            if (!style) {
                out.problems.push_back(siteProblem(boundary.id, "railing_style_unknown", BuildSeverity::Warning,
                                                   "Fence " + boundary.id + " uses the railing style " + boundary.style +
                                                       ", which is not installed, so it is built with posts and rails."));
                style = findRailingStyle("posts_rails");
                if (!style) return;
            }
        }
        if (lineCrosses(line, inside)) {
            out.problems.push_back(siteProblem(boundary.id, "site_overlaps_building", BuildSeverity::Warning,
                                               word + boundary.id + " crosses the building on " + ground.name + "."));
        }
        for (std::size_t i = 0; i < boundary.gates.size(); ++i) {
            const Gate& gate = boundary.gates[i];
            const auto has = [&](const std::vector<std::size_t>& list) { return std::find(list.begin(), list.end(), i) != list.end(); };
            if (has(layout.offLine)) {
                out.problems.push_back(siteProblem(gate.id, "gate_off_boundary", BuildSeverity::Error,
                                                   "Gate " + gate.id + " does not lie wholly on one straight piece of " +
                                                       boundary.id + ", so it is left out."));
            } else if (has(layout.overlapping)) {
                out.problems.push_back(siteProblem(gate.id, "gate_off_boundary", BuildSeverity::Error,
                                                   "Gate " + gate.id + " overlaps another gate of " + boundary.id +
                                                       ", so it is left out."));
            }
        }

        const BoundaryWallStyle wallStyle(boundary.thickness);
        const RailingStyle& used = wall ? static_cast<const RailingStyle&>(wallStyle) : *style;
        const std::string slot = partSlot(project, wall ? Surface::BoundaryWall : Surface::Fence, boundary.material).slot;
        const std::string glassSlot = partSlot(project, Surface::Glass, std::nullopt).slot;

        BuildPart part;
        part.object = boundary.id + (wall ? "_Wall" : "_Fence");
        part.kind = "site";
        part.id = boundary.id;
        part.bevel = wall;
        for (const std::vector<Vec2>& stretch : layout.stretches) {
            railing::addRuns(part, groundRuns(stretch), used, boundary.height, slot, glassSlot);
        }
        if (!part.prisms.empty() || !part.sweeps.empty()) out.parts.push_back(std::move(part));

        const double leafTop = wall ? boundary.height - kCopingHeight : boundary.height;
        for (const PlacedGate& placed : layout.gates) {
            const Gate& gate = boundary.gates[placed.index];
            const std::optional<std::string> material = gate.material ? gate.material : (wall ? std::nullopt : boundary.material);
            const std::string gateSlot = partSlot(project, Surface::Fence, material).slot;
            const RailingRun run = groundRun(linePointAt(line, placed.from), linePointAt(line, placed.to));
            BuildPart leaf;
            leaf.object = gate.id + "_Gate";
            leaf.kind = "gate";
            leaf.id = gate.id;
            leaf.bevel = false;
            railing::addPieces(leaf, run, gatePieces(placed.to - placed.from, leafTop, gate.sliding), gateSlot, gateSlot);
            leaf.collision.push_back(runBox(run, gate.sliding ? kSlideOffset + kGateMember : kGateMember, leafTop));
            if (!leaf.prisms.empty()) out.parts.push_back(std::move(leaf));
        }
    }

    // What the ground is cut round below ground level: the outline of every floor below the ground floor, its
    // courtyards included (a light well stays open down to its floor), and the footprints of the stairs and
    // ramps on those floors, which may stand outside their walls.
    static Clipper2Lib::PathsD sunkenOutlines(const Plan& plan, const Floor& ground)
    {
        Clipper2Lib::PathsD out;
        const auto groundIndex = floorIndex(plan, ground.id);
        for (std::size_t i = 0; groundIndex && i < *groundIndex; ++i) {
            const Floor& floor = plan.floors[i];
            for (const PlanArea& area : floorFootprint(floor)) {
                if (area.outline.size() >= 3) out.push_back(leftPath(area.outline));
            }
            for (const Stair& stair : floor.stairs) {
                const StairLayout layout = stairLayout(plan, floor, stair);
                if (layout.status.ok() && layout.footprint.size() >= 3) out.push_back(leftPath(layout.footprint));
            }
            // A light well is cut out of the ground as far as its retaining walls reach.
            for (const LightWell* well : builtLightWells(plan, floor)) {
                const Clipper2Lib::PathsD pit{leftPath(parts::pointsOf(well->outline))};
                for (const Clipper2Lib::PathD& ring : offsetByTurning(pit, well->wallThickness)) out.push_back(ring);
            }
        }
        return out;
    }

    // How far below ground level the deepest floor below ground reaches, with its slab, in metres. Zero when no
    // floor is below ground.
    static double sunkenDepth(const Plan& plan)
    {
        const std::vector<double> levels = floorElevations(plan);
        double deepest = 0.0;
        for (std::size_t i = 0; i < levels.size() && i < plan.floors.size(); ++i) {
            if (levels[i] < -1e-6) deepest = std::max(deepest, -levels[i] + plan.floors[i].slabThickness);
        }
        return deepest;
    }

    // Earth faces down the edges of a hole in the ground that lie along a cut for a floor below ground (cutRings,
    // plan coordinates), facing into the hole, so the view past the top of a basement wall shows earth and not a
    // gap. The hole is a ring of the ground face, turning clockwise seen from above.
    static void cutFaces(BuildPart& part, const std::vector<Vec2>& hole, const Clipper2Lib::PathsD& cutRings,
                         double depth, const std::string& slot)
    {
        if (cutRings.empty() || depth <= 1e-6) return;
        const auto along = [&](Vec2 world) {
            const Vec2 plan = worldToPlan(world);
            double nearest = 1e300;
            for (const Clipper2Lib::PathD& ring : cutRings) {
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    const Clipper2Lib::PointD& a = ring[i];
                    const Clipper2Lib::PointD& b = ring[(i + 1) % ring.size()];
                    const double dx = b.x - a.x;
                    const double dy = b.y - a.y;
                    const double len2 = dx * dx + dy * dy;
                    const double t = len2 > 0.0 ? std::clamp(((plan.x - a.x) * dx + (plan.y - a.y) * dy) / len2, 0.0, 1.0) : 0.0;
                    nearest = std::min(nearest, std::hypot(plan.x - (a.x + dx * t), plan.y - (a.y + dy * t)));
                }
            }
            return nearest < 1e-4;
        };
        for (std::size_t i = 0; i < hole.size(); ++i) {
            const Vec2 p = hole[i];
            const Vec2 q = hole[(i + 1) % hole.size()];
            if (std::hypot(q.x - p.x, q.y - p.y) < 1e-6 || !along({0.5 * (p.x + q.x), 0.5 * (p.y + q.y)})) continue;
            part.faces.push_back({{{p.x, p.y, -depth}, {q.x, q.y, -depth}, {q.x, q.y, 0.0}, {p.x, p.y, 0.0}}, {}, slot});
        }
    }

    // The ground plane over everything built and margin round it, with holes where the building and its
    // foundation band, the floors below ground and their stairs, the site surfaces and the skirted decks of the
    // ground floor stand.
    static void groundPart(const Project& project, const Floor& ground, const Clipper2Lib::PathsD& standing,
                           const Clipper2Lib::PathsD& surfaceOutlines, PartOutput& out)
    {
        const Plan& plan = project.plan;
        const Clipper2Lib::PathsD sunken = sunkenOutlines(plan, ground);
        constexpr double kHuge = std::numeric_limits<double>::max();
        double x0 = kHuge, y0 = kHuge, x1 = -kHuge, y1 = -kHuge;
        for (const Floor& floor : plan.floors) {
            for (const PlanArea& area : floorFootprint(floor)) {
                for (const Vec2& p : area.outline) widen(x0, y0, x1, y1, p);
            }
            for (const Deck& deck : floor.decks) {
                for (const PlanXY& p : deck.outline) widen(x0, y0, x1, y1, {p.x, p.y});
            }
        }
        for (const Clipper2Lib::PathD& path : sunken) {
            for (const Clipper2Lib::PointD& p : path) widen(x0, y0, x1, y1, {p.x, p.y});
        }
        for (const SiteBoundary& boundary : plan.site.boundaries) {
            for (const PlanXY& p : boundary.points) widen(x0, y0, x1, y1, {p.x, p.y});
        }
        for (const SiteSurface& surface : plan.site.surfaces) {
            for (const PlanXY& p : surface.outline) widen(x0, y0, x1, y1, {p.x, p.y});
        }
        if (x0 > x1 || y0 > y1) return;
        const double m = plan.site.ground.margin;
        x0 -= m;
        y0 -= m;
        x1 += m;
        y1 += m;
        if ((x1 - x0) * (y1 - y0) < 1e-6) return;
        const Clipper2Lib::PathsD rectangle{leftPath({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}})};

        Clipper2Lib::PathsD holes = standing;
        holes.insert(holes.end(), sunken.begin(), sunken.end());
        holes.insert(holes.end(), surfaceOutlines.begin(), surfaceOutlines.end());
        for (const Deck& deck : ground.decks) {
            if (!deck.skirt || !(deck.top - deck.thickness > 1e-6)) continue;
            const std::vector<Vec2> points = parts::pointsOf(deck.outline);
            if (!parts::simpleOutline(points)) continue;
            const Clipper2Lib::PathsD skirt = offsetByTurning({leftPath(detail::withoutRepeats(points))}, -kSkirtInset);
            holes.insert(holes.end(), skirt.begin(), skirt.end());
        }

        const std::vector<RingPiece> pieces = piecesOf(clipAndTidy(Clipper2Lib::ClipType::Difference, rectangle, holes));
        if (pieces.empty()) return;
        BuildPart part;
        part.object = "Site_Ground";
        part.kind = "site";
        part.id = "ground";
        part.bevel = false;
        const std::string slot = partSlot(project, Surface::Ground, plan.site.ground.material).slot;
        const double cutDepth = sunkenDepth(plan);
        const Clipper2Lib::PathsD cutRings = cutDepth > 1e-6 ? clipAndTidy(Clipper2Lib::ClipType::Union, sunken, {}) : Clipper2Lib::PathsD{};
        for (const RingPiece& piece : pieces) {
            const WorldPolygon polygon = worldPolygon(piece);
            part.faces.push_back(parts::flatFace(polygon, 0.0, slot));
            addCollision(part, polygon, -kGroundDepth, 0.0);
            for (const std::vector<Vec2>& hole : polygon.holes) cutFaces(part, hole, cutRings, cutDepth, slot);
        }
        out.parts.push_back(std::move(part));
    }
};

const PartMakerRegistrar registrar(std::make_unique<SiteMaker>());

}

}
