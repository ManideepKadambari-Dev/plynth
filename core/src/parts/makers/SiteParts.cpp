#include "plynth/core/BelowGround.h"
#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Columns.h"
#include "plynth/core/Decks.h"
#include "plynth/core/Facade.h"
#include "plynth/core/FacadeTrim.h"
#include "plynth/core/Railings.h"
#include "plynth/core/Site.h"
#include "plynth/core/Stairs.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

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
constexpr double kBandReach = 1e-4;        // metres a stopping band runs past the end of its boundary
constexpr double kFenceClearance = 0.05;   // metres a fence stops short of a wall face, clear of its end post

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

// A box along a run, half wide on each side, from the run's foot to top above it, anticlockwise.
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
    box.bottom = run.start.z;
    box.top = run.start.z + top;
    return box;
}

// The convex hull of some world points, anticlockwise.
std::vector<Vec2> hullOf(std::vector<Vec2> points)
{
    std::sort(points.begin(), points.end(), [](const Vec2& a, const Vec2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    points.erase(std::unique(points.begin(), points.end(),
                             [](const Vec2& a, const Vec2& b) { return std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9; }),
                 points.end());
    if (points.size() < 3) return {};
    const auto cross = [](const Vec2& o, const Vec2& a, const Vec2& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<Vec2> hull(points.size() * 2);
    std::size_t k = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        while (k >= 2 && cross(hull[k - 2], hull[k - 1], points[i]) <= 0.0) --k;
        hull[k++] = points[i];
    }
    for (std::size_t i = points.size() - 1, low = k + 1; i > 0; --i) {
        while (k >= low && cross(hull[k - 2], hull[k - 1], points[i - 1]) <= 0.0) --k;
        hull[k++] = points[i - 1];
    }
    hull.resize(k - 1);
    return hull;
}

// What the ground floor's cladding, bands and stairs cover on the plan where they reach down into a surface of up to
// maxThickness: the outside strip of each cladding zone, the footprint of each stretch of a band and of each stair, so
// a surface is cut back round them and does not run through them. Doorways are left open at floor level. Everything is in
// plan coordinates, as the surfaces are.
Clipper2Lib::PathsD facadeStanding(const PartInput& input, const Floor& ground, double maxThickness)
{
    Clipper2Lib::PathsD out;
    const FloorBuild* build = nullptr;
    if (input.floors) {
        for (const FloorBuild& candidate : *input.floors) {
            if (candidate.id == ground.id) build = &candidate;
        }
    }
    Clipper2Lib::PathsD doorways;
    for (const Wall& wall : ground.walls) {
        if (!isSolidWall(wall) || wall.cladding.empty()) continue;
        const WallCurve curve = wallCurve(ground, wall);
        if (!curve.valid || !(curve.length > 0.0)) continue;
        for (const CladdingZone& zone : wall.cladding) {
            if (zone.bottom > maxThickness + 1e-9 || zone.depth <= 0.0) continue;
            const double side = zone.side == WallSide::Right ? 1.0 : -1.0;
            const double from = std::clamp(zone.start, 0.0, curve.length);
            const double to = std::clamp(zone.end, 0.0, curve.length);
            if (to - from <= 1e-6) continue;
            const int steps = curve.curved ? std::max(2, static_cast<int>(std::ceil((to - from) / 0.25))) : 1;
            std::vector<Vec2> near;
            std::vector<Vec2> far;
            for (int i = 0; i <= steps; ++i) {
                const double at = from + (to - from) * i / steps;
                const Vec2 centre = pointAlong(curve, at);
                const Vec2 right = rightOf(tangentAlong(curve, at));
                near.push_back({centre.x + right.x * side * wall.thickness / 2.0, centre.y + right.y * side * wall.thickness / 2.0});
                const double out2 = wall.thickness / 2.0 + zone.depth;
                far.push_back({centre.x + right.x * side * out2, centre.y + right.y * side * out2});
            }
            std::vector<Vec2> ring = near;
            ring.insert(ring.end(), far.rbegin(), far.rend());
            out.push_back(leftPath(detail::withoutRepeats(ring)));
            if (build) {
                for (const OpeningBuild& opening : build->openings) {
                    if (opening.wall == wall.id && opening.sill <= 1e-9) {
                        doorways.push_back(parts::doorwayCut(opening, wall.thickness / 2.0 + zone.depth + parts::kDoorwayCutMargin));
                    }
                }
            }
        }
    }
    if (build) {
        for (const StairBuild& stair : build->stairs) {
            std::vector<Vec2> foot;
            for (const Vec2& p : stair.hole.outline) foot.push_back(worldToPlan(p));
            if (foot.size() >= 3) out.push_back(leftPath(detail::withoutRepeats(foot)));
        }
        for (const FacadeBand& band : ground.bands) {
            for (const Sweep& sweep : bandBuild(ground, *build, band).sweeps) {
                // A band that goes all round ends where it starts.
                const std::size_t count = sweep.sections.size();
                const std::size_t stretches = sweep.closed ? count : (count > 0 ? count - 1 : 0);
                for (std::size_t i = 0; i < stretches; ++i) {
                    std::vector<Vec2> points;
                    double low = std::numeric_limits<double>::infinity();
                    for (const std::size_t k : {i, (i + 1) % count}) {
                        for (const Vec3& p : sweep.sections[k]) {
                            points.push_back(worldToPlan({p.x, p.y}));
                            low = std::min(low, p.z);
                        }
                    }
                    if (low > maxThickness + 1e-9) continue;
                    const std::vector<Vec2> hull = hullOf(points);
                    if (hull.size() >= 3) out.push_back(leftPath(hull));
                }
            }
        }
    }
    if (out.empty()) return out;
    Clipper2Lib::PathsD united = clipped(Clipper2Lib::ClipType::Union, out, {});
    if (!doorways.empty()) united = clipped(Clipper2Lib::ClipType::Difference, united, doorways);
    return united;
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

// The plan band a boundary stands on: its stretches (its gates left open) widened by half on each side. With a
// reach, each stretch's ends run that far on, so a line that starts exactly at an end counts as inside the band.
Clipper2Lib::PathsD stretchBand(const BoundaryLayout& layout, double half, double reach = 0.0)
{
    Clipper2Lib::PathsD lines;
    for (const std::vector<Vec2>& stretch : layout.stretches) {
        Clipper2Lib::PathD path;
        for (const Vec2& p : stretch) path.emplace_back(p.x, p.y);
        if (path.size() >= 2 && reach > 0.0) {
            const auto push = [&](Clipper2Lib::PointD& end, const Clipper2Lib::PointD& next) {
                const double len = std::hypot(end.x - next.x, end.y - next.y);
                if (len < 1e-12) return;
                end.x += (end.x - next.x) / len * reach;
                end.y += (end.y - next.y) / len * reach;
            };
            push(path.front(), path[1]);
            push(path.back(), path[path.size() - 2]);
        }
        if (path.size() >= 2) lines.push_back(std::move(path));
    }
    if (lines.empty() || !(half > 0.0)) return {};
    return Clipper2Lib::InflatePaths(lines, half, Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Butt, 4.0, kRingDigits);
}

// The parts of the lines that lie outside the areas, each at least kSamePoint long.
std::vector<std::vector<Vec2>> outsideOf(const std::vector<std::vector<Vec2>>& lines, const Clipper2Lib::PathsD& areas)
{
    if (areas.empty()) return lines;
    Clipper2Lib::ClipperD clipper(kRingDigits);
    Clipper2Lib::PathsD subject;
    for (const std::vector<Vec2>& line : lines) {
        Clipper2Lib::PathD path;
        for (const Vec2& p : line) path.emplace_back(p.x, p.y);
        if (path.size() >= 2) subject.push_back(std::move(path));
    }
    clipper.AddOpenSubject(subject);
    clipper.AddClip(areas);
    Clipper2Lib::PathsD closed;
    Clipper2Lib::PathsD open;
    clipper.Execute(Clipper2Lib::ClipType::Difference, Clipper2Lib::FillRule::NonZero, closed, open);
    std::vector<std::vector<Vec2>> out;
    for (const Clipper2Lib::PathD& path : open) {
        std::vector<Vec2> line;
        double length = 0.0;
        for (const Clipper2Lib::PointD& p : path) {
            if (!line.empty()) length += distance(line.back(), {p.x, p.y});
            line.push_back({p.x, p.y});
        }
        if (line.size() >= 2 && length >= site::kSamePoint) out.push_back(std::move(line));
    }
    return out;
}

// Says whether boundary a cuts boundary b where they meet: a wall cuts every fence, and of two walls the taller,
// then the thicker, then the one listed by the lower id cuts the other, so the two never stand in each other.
bool cuts(const SiteBoundary& a, const SiteBoundary& b)
{
    if (a.kind != BoundaryKind::Wall || a.id == b.id) return false;
    if (b.kind != BoundaryKind::Wall) return true;
    if (std::fabs(a.height - b.height) > 1e-9) return a.height > b.height;
    if (std::fabs(a.thickness - b.thickness) > 1e-9) return a.thickness > b.thickness;
    return a.id < b.id;
}

// The areas a boundary stops at: the bands of the walls that cut it. Where two walls are nearly as high the band
// takes in the coping's overhang too, so the copings do not overlap; a fence stops clear of its end post.
Clipper2Lib::PathsD stopsFor(const SiteBoundary& boundary, const std::vector<SiteBoundary>& all,
                             const std::vector<BoundaryLayout>& layouts)
{
    Clipper2Lib::PathsD out;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (!cuts(all[i], boundary)) continue;
        double half = all[i].thickness / 2.0;
        if (boundary.kind != BoundaryKind::Wall) half += kFenceClearance;
        else if (std::fabs(all[i].height - boundary.height) < kCopingHeight) half += kCopingOverhang;
        const Clipper2Lib::PathsD band = stretchBand(layouts[i], half, kBandReach);
        out.insert(out.end(), band.begin(), band.end());
    }
    return out;
}

// The height of the top of the site surface under a plan point, 0 where there is none.
double surfaceTopAt(const std::vector<SiteSurface>& surfaces, Vec2 p)
{
    double top = 0.0;
    for (const SiteSurface& surface : surfaces) {
        if (surface.thickness < kFlatSurface) continue;
        const std::vector<Vec2> ring = parts::pointsOf(surface.outline);
        if (ring.size() >= 3 && insidePolygon(p, ring)) top = std::max(top, surface.thickness);
    }
    return top;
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
            const Clipper2Lib::PathsD band = parts::foundationBandPaths(plan.foundation, ground, 0.0, &project.settings.trim);
            standing.insert(standing.end(), band.begin(), band.end());
        }

        std::vector<BoundaryLayout> layouts;
        for (const SiteBoundary& boundary : plan.site.boundaries) layouts.push_back(boundaryLayout(boundary));
        // What a surface is cut round besides the building: the boundary walls standing through it and the decks of
        // the ground floor that reach down into it.
        Clipper2Lib::PathsD wallBands;
        for (std::size_t i = 0; i < layouts.size(); ++i) {
            if (plan.site.boundaries[i].kind != BoundaryKind::Wall) continue;
            const Clipper2Lib::PathsD band = stretchBand(layouts[i], plan.site.boundaries[i].thickness / 2.0);
            wallBands.insert(wallBands.end(), band.begin(), band.end());
        }

        Clipper2Lib::PathsD surfaceOutlines;
        double thickest = 0.0;
        for (const SiteSurface& surface : plan.site.surfaces) thickest = std::max(thickest, surface.thickness);
        Clipper2Lib::PathsD paved = standing;
        const Clipper2Lib::PathsD facade = facadeStanding(input, ground, thickest);
        paved.insert(paved.end(), facade.begin(), facade.end());
        surfaceParts(project, ground, footprint, paved, wallBands, out, surfaceOutlines);
        const std::vector<RingPiece> inside = buildingInside(footprint);
        for (std::size_t i = 0; i < plan.site.boundaries.size(); ++i) {
            const SiteBoundary& boundary = plan.site.boundaries[i];
            boundaryParts(project, ground, boundary, layouts[i], stopsFor(boundary, plan.site.boundaries, layouts), inside, out);
        }
        if (plan.site.ground.enabled) groundPart(project, ground, standing, surfaceOutlines, out);
        return out;
    }

private:
    // One part per site surface, cut back where the building or a later surface stands. Only a reach into the
    // footprint itself is a warning. Adds the outline of every surface that is built to outlines.
    static void surfaceParts(const Project& project, const Floor& ground, const Clipper2Lib::PathsD& footprint,
                             const Clipper2Lib::PathsD& standing, const Clipper2Lib::PathsD& wallBands, PartOutput& out,
                             Clipper2Lib::PathsD& outlines)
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
            cutters.insert(cutters.end(), wallBands.begin(), wallBands.end());
            for (const Deck& deck : ground.decks) {
                const std::vector<Vec2> points = parts::pointsOf(deck.outline);
                if (deck.top - deck.thickness < std::max(surface.thickness, 0.0) - 1e-9 && parts::simpleOutline(points)) {
                    cutters.push_back(leftPath(detail::withoutRepeats(points)));
                }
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
                              const BoundaryLayout& layout, const Clipper2Lib::PathsD& stops,
                              const std::vector<RingPiece>& inside, PartOutput& out)
    {
        const bool wall = boundary.kind == BoundaryKind::Wall;
        const std::string word = wall ? "Boundary wall " : "Fence ";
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
        for (const std::vector<Vec2>& stretch : outsideOf(layout.stretches, stops)) {
            railing::addRuns(part, groundRuns(stretch), used, boundary.height, slot, glassSlot);
        }
        if (!part.prisms.empty() || !part.sweeps.empty()) out.parts.push_back(std::move(part));

        const double leafTop = wall ? boundary.height - kCopingHeight : boundary.height;
        for (const PlacedGate& placed : layout.gates) {
            const Gate& gate = boundary.gates[placed.index];
            const std::optional<std::string> material = gate.material ? gate.material : (wall ? std::nullopt : boundary.material);
            const std::string gateSlot = partSlot(project, Surface::Fence, material).slot;
            // A leaf stops at a wall that cuts this boundary and stands on the surface under it, not in it.
            const std::vector<Vec2> span{linePointAt(line, placed.from), linePointAt(line, placed.to)};
            const std::vector<std::vector<Vec2>> spans = outsideOf(std::vector<std::vector<Vec2>>{span}, stops);
            if (spans.empty()) continue;
            const auto longest = std::max_element(spans.begin(), spans.end(), [](const auto& a, const auto& b) {
                return distance(a.front(), a.back()) < distance(b.front(), b.back());
            });
            const Vec2 from = longest->front();
            const Vec2 to = longest->back();
            RailingRun run = groundRun(from, to);
            const double lift = surfaceTopAt(project.plan.site.surfaces, {(from.x + to.x) / 2.0, (from.y + to.y) / 2.0});
            run.start.z += lift;
            run.end.z += lift;
            BuildPart leaf;
            leaf.object = gate.id + "_Gate";
            leaf.kind = "gate";
            leaf.id = gate.id;
            leaf.bevel = false;
            railing::addPieces(leaf, run, gatePieces(distance(from, to), leafTop, gate.sliding), gateSlot, gateSlot);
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
            const std::vector<Vec2> points = parts::pointsOf(deck.outline);
            if (!parts::simpleOutline(points)) continue;
            const Clipper2Lib::PathsD outline{leftPath(detail::withoutRepeats(points))};
            if (deck.skirt && deck.top - deck.thickness > 1e-6) {
                const Clipper2Lib::PathsD skirt = offsetByTurning(outline, -kSkirtInset);
                holes.insert(holes.end(), skirt.begin(), skirt.end());
            } else if (deck.top - deck.thickness < 1e-6) {
                // A deck that reaches the ground stands in it: the ground stops at its edge instead of running
                // through it.
                holes.insert(holes.end(), outline.begin(), outline.end());
            }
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
