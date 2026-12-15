#include "plynth/core/Trim.h"

#include "plynth/core/ArchDetails.h"
#include "plynth/core/Facade.h"
#include "plynth/core/SplitLevels.h"
#include "plynth/core/TrimProfiles.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/WallSlope.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <utility>

namespace plynth {

namespace {

constexpr double kSampleStep = 0.05;      // edges are tested for gaps at this spacing, then the edge is found exactly
constexpr double kFaceReach = 0.01;       // how far past half the thickness a point still counts as on the wall face
constexpr double kMinPieceLength = 0.01;  // shorter pieces of trim are dropped
constexpr double kMaxMitreStretch = 4.0;  // a very sharp corner does not stretch a section further than this
constexpr double kCasingStep = 0.005;     // a casing's free width is tested at this spacing
constexpr double kCasingProbe = 0.005;    // how far off a wall face a casing's free width is tested
constexpr double kMinCasingWidth = 0.02;  // a face with less free width beside a door gets no casing

// Small sums and products of world vectors.
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 scale(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(Vec3 a) { return std::sqrt(dot(a, a)); }

// A vector made one long, or zero when it has no length.
Vec3 unit(Vec3 a)
{
    const double l = length(a);
    return l > 1e-12 ? scale(a, 1.0 / l) : Vec3{};
}

// Sweeps a profile along a path with an up direction at each point.
Sweep sweepWithUps(std::vector<Vec3> path, std::vector<Vec3> ups, bool closed, const std::vector<Vec2>& profile)
{
    std::vector<Vec3> points;
    std::vector<Vec3> pointUps;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (!points.empty() && length(sub(path[i], points.back())) < 1e-6) continue;
        points.push_back(path[i]);
        pointUps.push_back(ups[i]);
    }
    if (closed) {
        while (points.size() > 1 && length(sub(points.front(), points.back())) < 1e-6) {
            points.pop_back();
            pointUps.pop_back();
        }
    }
    Sweep sweep;
    sweep.closed = closed && points.size() >= 3;
    if (points.size() < 2 || profile.size() < 3) return {};
    const std::size_t n = points.size();
    for (std::size_t k = 0; k < n; ++k) {
        const Vec3 up = unit(pointUps[k]);
        const bool hasBefore = sweep.closed || k > 0;
        const bool hasAfter = sweep.closed || k + 1 < n;
        const Vec3 before = hasBefore ? unit(sub(points[k], points[(k + n - 1) % n])) : Vec3{};
        const Vec3 after = hasAfter ? unit(sub(points[(k + 1) % n], points[k])) : Vec3{};
        const Vec3 sideBefore = unit(cross(hasBefore ? before : after, up));
        const Vec3 sideAfter = unit(cross(hasAfter ? after : before, up));
        Vec3 side = unit(add(sideBefore, sideAfter));
        double stretch = 1.0;
        const double c = dot(side, sideAfter);
        if (length(side) < 1e-9) {
            side = sideAfter;
        } else if (c > 1e-9) {
            stretch = std::min(kMaxMitreStretch, 1.0 / c);
        }
        std::vector<Vec3> section;
        section.reserve(profile.size());
        for (const Vec2& p : profile) section.push_back(add(points[k], add(scale(side, p.x * stretch), scale(up, p.y))));
        sweep.sections.push_back(std::move(section));
    }
    return sweep;
}

// The profile outline a style uses, and whether its profile was missing.
std::vector<Vec2> styleOutline(const TrimStyle& style, bool& missing)
{
    const TrimProfile* profile = findTrimProfile(style.profile);
    missing = profile == nullptr;
    if (!profile) profile = findTrimProfile(kSquareProfileId);
    if (!profile) return {};
    return profile->outline(style.height, style.depth);
}

// Says whether a world point lies in any of the polygons.
bool inPolygons(Vec2 p, const std::vector<WorldPolygon>& polygons)
{
    for (const WorldPolygon& poly : polygons) {
        if (!insidePolygon(p, poly.outline)) continue;
        bool inHole = false;
        for (const auto& hole : poly.holes) inHole = inHole || insidePolygon(p, hole);
        if (!inHole) return true;
    }
    return false;
}

// A gap of a wall: a stretch along its centre line where trim stops.
struct WallGap {
    double from = 0.0;
    double to = 0.0;
};

// Says whether a world point on a face of a wall lies in one of the wall's gaps.
bool inWallGap(Vec2 world, const Wall& wall, const WallCurve& curve, const std::vector<WallGap>& gaps)
{
    if (gaps.empty() || !curve.valid) return false;
    const CurveProjection p = projectOntoCurve({world.x, -world.y}, curve);
    if (p.distance > wall.thickness / 2.0 + kFaceReach) return false;
    return std::any_of(gaps.begin(), gaps.end(), [&](const WallGap& g) { return p.offset > g.from && p.offset < g.to; });
}

// Cuts the qualifying edges of a ring into paths, leaving out every point the gap test marks. Each path comes
// with whether it is closed. qualifies says which edges get trim; cut says, for an edge and a point on it,
// whether the point is in a gap.
std::vector<std::pair<std::vector<Vec2>, bool>> ringPaths(const WallRing& ring, const std::function<bool(std::size_t)>& qualifies,
                                                          const std::function<bool(std::size_t, Vec2)>& cut)
{
    std::vector<std::pair<std::vector<Vec2>, bool>> out;
    const std::size_t n = ring.points.size();
    if (n < 3 || ring.edges.size() != n) return out;

    // Runs of qualifying edges in ring order.
    bool all = true;
    std::size_t firstOff = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!qualifies(i)) {
            if (all) firstOff = i;
            all = false;
        }
    }
    std::vector<std::vector<std::size_t>> runs;
    if (all) {
        runs.emplace_back();
        for (std::size_t i = 0; i < n; ++i) runs.back().push_back(i);
    } else {
        std::vector<std::size_t> run;
        for (std::size_t step = 1; step <= n; ++step) {
            const std::size_t i = (firstOff + step) % n;
            if (qualifies(i)) {
                run.push_back(i);
            } else if (!run.empty()) {
                runs.push_back(run);
                run.clear();
            }
        }
        if (!run.empty()) runs.push_back(run);
    }

    for (const auto& run : runs) {
        std::vector<std::vector<Vec2>> pieces;
        std::vector<Vec2> current;
        bool cutSeen = false;
        bool startedOutside = false;
        auto flush = [&]() {
            if (current.size() >= 2) pieces.push_back(current);
            current.clear();
        };
        for (std::size_t k = 0; k < run.size(); ++k) {
            const std::size_t i = run[k];
            const Vec2 a = ring.points[i];
            const Vec2 b = ring.points[(i + 1) % n];
            auto at = [&](double t) { return Vec2{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; };
            bool inside = cut(i, a);
            if (k == 0) startedOutside = !inside;
            if (inside) {
                if (!current.empty()) cutSeen = true;
                flush();
            } else if (current.empty()) {
                current.push_back(a);
            }
            const int samples = std::max(1, static_cast<int>(std::ceil(distance(a, b) / kSampleStep)));
            double t0 = 0.0;
            for (int s = 1; s <= samples; ++s) {
                const double t1 = static_cast<double>(s) / samples;
                const bool next = cut(i, at(t1));
                if (next != inside) {
                    double lo = t0, hi = t1;
                    for (int it = 0; it < 50; ++it) {
                        const double mid = (lo + hi) / 2.0;
                        if (cut(i, at(mid)) == inside) lo = mid;
                        else hi = mid;
                    }
                    const Vec2 edge = at((lo + hi) / 2.0);
                    if (inside) {
                        current = {edge};
                    } else {
                        current.push_back(edge);
                        flush();
                    }
                    inside = next;
                    cutSeen = true;
                }
                t0 = t1;
            }
            if (!inside) current.push_back(b);
        }
        const bool endedOutside = !current.empty();
        flush();
        if (all && !cutSeen && startedOutside && pieces.size() == 1) {
            std::vector<Vec2> loop = pieces.front();
            loop.pop_back();
            out.push_back({std::move(loop), true});
            continue;
        }
        if (all && startedOutside && endedOutside && pieces.size() >= 2) {
            // The last piece ends where the first begins, at the ring's first point: join them.
            std::vector<Vec2> joined = pieces.back();
            joined.insert(joined.end(), pieces.front().begin() + 1, pieces.front().end());
            pieces.front() = std::move(joined);
            pieces.pop_back();
        }
        for (auto& piece : pieces) out.push_back({std::move(piece), false});
    }
    return out;
}

// The length of a polyline.
double polylineLength(const std::vector<Vec2>& points)
{
    double total = 0.0;
    for (std::size_t i = 1; i < points.size(); ++i) total += distance(points[i - 1], points[i]);
    return total;
}

// Trim along the room faces of the walls: skirting at the floor or cornice at the ceiling.
std::vector<Sweep> faceTrim(const Floor& floor, const FloorBuild& build, const TrimSettings& settings, TrimKind kind,
                            const std::vector<Vec2>& profile, const std::vector<WorldPolygon>& skip,
                            const TrimOptions& options)
{
    const TrimStyle& style = trimStyle(settings, kind);
    const bool skirting = kind == TrimKind::Skirting;
    const double z = skirting ? build.elevation : build.elevation + floor.ceilingHeight - style.height;
    const bool split = usesSplitLevels(floor);
    // Where a room's skirting or cornice runs: at its own floor or ceiling when the floor has split levels.
    const auto roomTrimZ = [&](const Id& room) {
        for (const RoomBuild& r : build.rooms) {
            if (r.id == room) return skirting ? r.floorZ : r.ceilingZ - style.height;
        }
        return z;
    };

    // The gaps each wall's openings make.
    std::vector<std::pair<const Wall*, std::vector<WallGap>>> wallGaps;
    for (const Wall& wall : floor.walls) {
        std::vector<WallGap> gaps;
        for (const Opening& o : floor.openings) {
            if (o.wall != wall.id) continue;
            if (skirting) {
                if (o.sill >= style.height - 1e-9) continue;
                double half = o.width / 2.0;
                if (o.type == OpeningType::Door && o.trim.casing.value_or(settings.casing.enabled)) {
                    half += settings.casing.height;
                }
                const OpeningClear clear = openingClearSpan(floor, o);
                gaps.push_back({std::min(o.offset - half, clear.from), std::max(o.offset + half, clear.to)});
            } else {
                if (o.sill + o.height <= floor.ceilingHeight - style.height + 1e-9) continue;
                const OpeningClear clear = openingClearSpan(floor, o);
                gaps.push_back({clear.from, clear.to});
            }
        }
        wallGaps.push_back({&wall, std::move(gaps)});
    }
    std::vector<WallCurve> curves;
    for (const Wall& wall : floor.walls) curves.push_back(wallCurve(floor, wall));

    // Whether the rooms of a type get this kind at all (issue 298).
    const auto roomAllows = [&](const Id& room) {
        if (!options.details) return true;
        const Room* r = findRoom(floor, room);
        return roomGetsTrim(*options.details, r ? r->type : std::optional<std::string>{}, kind);
    };

    const bool sloped = floorHasSlopedWalls(floor);
    std::vector<Sweep> sweeps;
    for (const WallSolid& solid : build.wallSolids) {
        if (!skirting && solid.height < floor.ceilingHeight - 1e-6) continue;
        std::vector<const WallRing*> rings = {&solid.outline};
        for (const WallRing& hole : solid.holes) rings.push_back(&hole);
        for (const WallRing* ring : rings) {
            // With split levels every room's faces get their own trim height, so a ring is cut by room.
            std::vector<Id> onRing{Id()};
            if (split) {
                onRing.clear();
                for (const WallEdge& e : ring->edges) {
                    if (!e.room.empty() && std::find(onRing.begin(), onRing.end(), e.room) == onRing.end()) onRing.push_back(e.room);
                }
            }
            for (const Id& only : onRing) {
                auto qualifies = [&](std::size_t i) {
                    return !ring->edges[i].room.empty() && (only.empty() || ring->edges[i].room == only)
                        && roomAllows(ring->edges[i].room);
                };
                const double zHere = only.empty() ? z : roomTrimZ(only);
                auto cut = [&](std::size_t i, Vec2 p) {
                    if (inPolygons(p, skip)) return true;
                    for (std::size_t w = 0; w < floor.walls.size(); ++w) {
                        if (floor.walls[w].id == ring->edges[i].wall) {
                            return inWallGap(p, floor.walls[w], curves[w], wallGaps[w].second);
                        }
                    }
                    return false;
                };
                for (const auto& [points, closed] : ringPaths(*ring, qualifies, cut)) {
                    if (!closed && polylineLength(points) < kMinPieceLength) continue;
                    std::vector<Vec3> path;
                    const double lift = zHere - build.elevation;
                    for (const Vec2& p : points) {
                        const Vec2 lean = sloped ? slopeAt(build.wallSolids, p) : Vec2{};
                        path.push_back({p.x + lean.x * lift, p.y + lean.y * lift, zHere});
                    }
                    Sweep s = sweepPath(path, closed, profile, {0.0, 0.0, 1.0});
                    if (!s.sections.empty()) sweeps.push_back(std::move(s));
                }
            }
        }
    }
    return sweeps;
}

// The world point of an opening's box (u along the wall, v up) on one face, following the wall's curve and
// moved out by clad, the depth of any cladding on that face.
Vec3 faceAt(const Floor& floor, const Wall& wall, const WallCurve& curve, const Opening& opening, double side,
            double foot, double elevation, Vec2 uv, double clad = 0.0)
{
    const double offset = opening.offset + uv.x;
    const Vec2 centre = pointAlong(curve, offset);
    const Vec2 right = rightOf(tangentAlong(curve, offset));
    const double out = faceOffsetAt(floor, wall, side, elevation + opening.sill + uv.y - foot) + side * clad;
    const Vec2 plan{centre.x + right.x * out, centre.y + right.y * out};
    const Vec2 world = planToWorld(plan);
    return {world.x, world.y, elevation + opening.sill + uv.y};
}

// The outward direction of one face of a wall at a distance along it, in world axes.
Vec3 faceNormal(const WallCurve& curve, double offset, double side)
{
    const Vec2 right = planToWorld(rightOf(tangentAlong(curve, offset)));
    return {right.x * side, right.y * side, 0.0};
}

// How far cladding stands out from one face of a wall at a place along it and a height above the floor, 0 where
// there is none. Trim on a clad face sits on the cladding instead of in it, where its face would flicker against
// the cladding's.
double claddingAt(const Wall& wall, double side, double offset, double height)
{
    double depth = 0.0;
    for (const CladdingZone& zone : wall.cladding) {
        if ((zone.side == WallSide::Right ? 1.0 : -1.0) != side) continue;
        if (offset < zone.start - 1e-9 || offset > zone.end + 1e-9) continue;
        if (height < zone.bottom - 1e-9 || height > zone.top + 1e-9) continue;
        depth = std::max(depth, zone.depth);
    }
    return depth;
}

// Says whether a world point lies in the walls of a floor: inside a wall solid's outline and in none of its holes.
bool inWalls(Vec2 world, const FloorBuild& build)
{
    for (const WallSolid& solid : build.wallSolids) {
        if (solid.outline.points.size() < 3 || !insidePolygon(world, solid.outline.points)) continue;
        bool inHole = false;
        for (const WallRing& hole : solid.holes) inHole = inHole || (hole.points.size() >= 3 && insidePolygon(world, hole.points));
        if (!inHole) return true;
    }
    return false;
}

// How wide a door casing can be on one face: the free width beside both jambs and above the head, at most the
// style's width. A casing that ran on into a wall meeting the face, or past the end of its own wall, would sit
// inside that wall and flicker against its face.
double casingRoom(const Floor& floor, const FloorBuild& build, const Wall& wall, const WallCurve& curve, const Opening& opening,
                  double side, double low, double high, double headTop, double width)
{
    const auto onFace = [&](double offset) {
        const Vec2 centre = pointAlong(curve, offset);
        const Vec2 right = rightOf(tangentAlong(curve, offset));
        const auto at = [&](double reach) {
            const double d = side * (wall.thickness / 2.0 + reach);
            return planToWorld({centre.x + right.x * d, centre.y + right.y * d});
        };
        return inWalls(at(-kCasingProbe), build) && !inWalls(at(kCasingProbe), build);
    };
    double room = std::min(width, wallHeight(floor, wall) - headTop);
    for (double t = kCasingStep; t < room + kCasingStep / 2.0; t += kCasingStep) {
        const double reach = std::min(t, room);
        if (!onFace(opening.offset + low - reach) || !onFace(opening.offset + high + reach)) {
            room = t - kCasingStep;
            break;
        }
    }
    return room;
}

// Casings round both faces of every door that has one: the project's setting unless the door says otherwise,
// with the door's own profile when it names one.
std::vector<Sweep> casingTrim(const Floor& floor, const FloorBuild& build, const TrimStyle& style, bool& profileMissing,
                              double bevel)
{
    std::vector<Sweep> sweeps;
    for (const OpeningBuild& ob : build.openings) {
        if (ob.type != OpeningType::Door || ob.outline.size() < 3 || ob.uncut) continue;
        const Opening* opening = findOpening(floor, ob.id);
        const Wall* wall = opening ? findWall(floor, opening->wall) : nullptr;
        if (!wall) continue;
        if (!opening->trim.casing.value_or(style.enabled)) continue;
        TrimStyle used = style;
        if (opening->trim.casingProfile) used.profile = *opening->trim.casingProfile;
        bool missing = false;
        const std::vector<Vec2> profile = bevelledOutline(styleOutline(used, missing), bevel, false, false);
        profileMissing = profileMissing || missing;
        if (profile.size() < 3) continue;
        std::vector<Vec2> swapped;
        for (const Vec2& p : profile) swapped.push_back({p.y, p.x});
        const WallCurve curve = wallCurve(floor, *wall);
        if (!curve.valid) continue;

        const std::vector<Vec2>& outline = ob.outline;
        const std::size_t n = outline.size();
        double bottom = outline[0].y;
        for (const Vec2& p : outline) bottom = std::min(bottom, p.y);
        auto isBottom = [&](std::size_t i) { return outline[i % n].y <= bottom + 1e-9; };
        std::size_t bottomCount = 0;
        for (std::size_t i = 0; i < n; ++i) bottomCount += isBottom(i) ? 1 : 0;

        std::vector<Vec2> uvPath;
        bool closed = false;
        if (bottomCount < 2) {
            uvPath = outline;
            closed = true;
        } else {
            std::size_t start = 0;
            for (std::size_t i = 0; i < n; ++i) {
                if (isBottom(i) && !isBottom(i + 1)) start = i;
            }
            uvPath.push_back(outline[start]);
            for (std::size_t step = 1; step < n; ++step) {
                const std::size_t i = (start + step) % n;
                uvPath.push_back(outline[i]);
                if (isBottom(i)) break;
            }
        }

        double low = outline[0].x, high = outline[0].x, top = outline[0].y;
        for (const Vec2& p : outline) {
            low = std::min(low, p.x);
            high = std::max(high, p.x);
            top = std::max(top, p.y);
        }

        for (double side : {1.0, -1.0}) {
            const double room = casingRoom(floor, build, *wall, curve, *opening, side, low, high, ob.sill + top, used.height);
            if (room < kMinCasingWidth - 1e-9) continue;
            std::vector<Vec2> sideProfile = swapped;
            if (room < used.height - 1e-9) {
                TrimStyle narrow = used;
                narrow.height = room;
                bool ignored = false;
                sideProfile.clear();
                for (const Vec2& p : bevelledOutline(styleOutline(narrow, ignored), bevel, false, false)) {
                    sideProfile.push_back({p.y, p.x});
                }
            }
            const double clad = claddingAt(*wall, side, opening->offset, ob.sill + top / 2.0);
            std::vector<Vec2> ordered = uvPath;
            // Seen from the right face the outline runs anticlockwise, which puts the profile's width away from
            // the hole; on the left face the path is walked the other way.
            if (side < 0.0) std::reverse(ordered.begin(), ordered.end());
            std::vector<Vec3> path;
            std::vector<Vec3> ups;
            for (const Vec2& uv : ordered) {
                path.push_back(faceAt(floor, *wall, curve, *opening, side, build.elevation, build.elevation + (ob.sill - opening->sill), uv, clad));
                ups.push_back(faceNormal(curve, opening->offset + uv.x, side));
            }
            Sweep s = sweepWithUps(path, ups, closed, sideProfile);
            if (!s.sections.empty()) sweeps.push_back(std::move(s));
        }
    }
    return sweeps;
}

// Sills on both faces of every window with a straight bottom of at least kMinSillWidth.
std::vector<Sweep> sillTrim(const Floor& floor, const FloorBuild& build, const TrimStyle& style,
                            const std::vector<Vec2>& profile)
{
    std::vector<Sweep> sweeps;
    for (const OpeningBuild& ob : build.openings) {
        if (ob.type != OpeningType::Window || ob.outline.size() < 3 || ob.uncut) continue;
        if (ob.sill <= 1e-9 || ob.cornerStart || ob.cornerEnd) continue;
        const Opening* opening = findOpening(floor, ob.id);
        const Wall* wall = opening ? findWall(floor, opening->wall) : nullptr;
        if (!wall) continue;
        if (!opening->trim.sill.value_or(style.enabled)) continue;
        const WallCurve curve = wallCurve(floor, *wall);
        if (!curve.valid) continue;
        double bottom = ob.outline[0].y;
        for (const Vec2& p : ob.outline) bottom = std::min(bottom, p.y);
        double low = 1e9, high = -1e9;
        int onBottom = 0;
        for (const Vec2& p : ob.outline) {
            if (p.y > bottom + 1e-9) continue;
            low = std::min(low, p.x);
            high = std::max(high, p.x);
            ++onBottom;
        }
        if (onBottom < 2 || high - low < kMinSillWidth - 1e-9) continue;
        const double from = opening->offset + low - kSillOverhang;
        const double to = opening->offset + high + kSillOverhang;
        const double z = build.elevation + ob.sill + bottom - style.height;
        for (double side : {1.0, -1.0}) {
            const double clad = claddingAt(*wall, side, opening->offset, ob.sill + bottom - style.height / 2.0);
            std::vector<Vec2> centre = curvePoints(curve, from, to);
            if (side < 0.0) std::reverse(centre.begin(), centre.end());
            std::vector<Vec3> path;
            for (std::size_t i = 0; i < centre.size(); ++i) {
                const double at = projectOntoCurve(centre[i], curve).offset;
                const Vec2 right = rightOf(tangentAlong(curve, at));
                const double out = faceOffsetAt(floor, *wall, side, z - build.elevation) + side * clad;
                const Vec2 world = planToWorld({centre[i].x + right.x * out, centre[i].y + right.y * out});
                path.push_back({world.x, world.y, z});
            }
            Sweep s = sweepPath(path, false, profile, {0.0, 0.0, 1.0});
            if (!s.sections.empty()) sweeps.push_back(std::move(s));
        }
    }
    return sweeps;
}

// Says whether a window of the build gets a shared corner sill: a corner window with corner glass, above the
// floor, with a flat bottom and its sill trim on.
bool cornerSillWindow(const Floor& floor, const OpeningBuild& ob, const TrimStyle& style)
{
    if (ob.type != OpeningType::Window || ob.outline.size() < 3 || ob.sill <= 1e-9) return false;
    if (!ob.cornerStart && !ob.cornerEnd) return false;
    const Opening* opening = findOpening(floor, ob.id);
    if (!opening || !opening->corner || !opening->trim.sill.value_or(style.enabled)) return false;
    if (const Wall* wall = findWall(floor, opening->wall); wall && wallIsSloped(*wall)) return false;
    double bottom = ob.outline[0].y;
    for (const Vec2& p : ob.outline) bottom = std::min(bottom, p.y);
    int onBottom = 0;
    for (const Vec2& p : ob.outline) onBottom += p.y <= bottom + 1e-9 ? 1 : 0;
    return onBottom >= 2;
}

// The two dimensional cross product.
double cross2(Vec2 a, Vec2 b)
{
    return a.x * b.y - a.y * b.x;
}

// Sills along the corner window chains of a floor: one sweep per face, mitred at every corner.
std::vector<Sweep> cornerSills(const Floor& floor, const FloorBuild& build, const TrimStyle& style,
                               const std::vector<Vec2>& profile)
{
    std::vector<Sweep> sweeps;
    std::vector<const OpeningBuild*> nodes;
    for (const OpeningBuild& ob : build.openings) {
        if (cornerSillWindow(floor, ob, style)) nodes.push_back(&ob);
    }
    const auto node = [&](const Id& id) -> const OpeningBuild* {
        for (const OpeningBuild* n : nodes) {
            if (n->id == id) return n;
        }
        return nullptr;
    };
    const auto linked = [&](const std::optional<OpeningCorner>& c) { return c && node(c->opening) != nullptr; };

    std::vector<Id> done;
    const auto isDone = [&](const Id& id) { return std::find(done.begin(), done.end(), id) != done.end(); };
    for (const OpeningBuild* seed : nodes) {
        if (isDone(seed->id)) continue;
        // Walks back to a free end of the chain, or round to the start when it is a ring.
        const OpeningBuild* first = seed;
        const OpeningBuild* came = nullptr;
        bool ring = false;
        while (true) {
            const OpeningBuild* back = nullptr;
            for (const auto* c : {&first->cornerStart, &first->cornerEnd}) {
                if (!linked(*c)) continue;
                const OpeningBuild* n = node((*c)->opening);
                if (n != came) back = n;
            }
            if (!back) break;
            if (back == seed) {
                ring = true;
                break;
            }
            came = first;
            first = back;
        }
        if (ring) first = seed;
        std::vector<const OpeningBuild*> chain{first};
        came = nullptr;
        while (true) {
            const OpeningBuild* at = chain.back();
            const OpeningBuild* next = nullptr;
            for (const auto* c : {&at->cornerStart, &at->cornerEnd}) {
                if (!linked(*c)) continue;
                const OpeningBuild* n = node((*c)->opening);
                if (n != came && n != at) next = n;
            }
            if (!next || next == chain.front() || chain.size() > nodes.size()) break;
            came = at;
            chain.push_back(next);
        }
        for (const OpeningBuild* ob : chain) done.push_back(ob->id);
        if (chain.size() < 2) continue;

        // Each wall of the chain: its curve, its tangent and the thickness.
        struct Leg {
            const OpeningBuild* ob;
            const Opening* opening;
            WallCurve curve;
            Vec2 tangent;
            double thickness;
            double low;
            double high;
        };
        std::vector<Leg> legs;
        bool ok = true;
        for (const OpeningBuild* ob : chain) {
            const Opening* opening = findOpening(floor, ob->id);
            const Wall* wall = opening ? findWall(floor, opening->wall) : nullptr;
            if (!wall) {
                ok = false;
                break;
            }
            Leg leg{ob, opening, wallCurve(floor, *wall), {}, wall->thickness, 1e9, -1e9};
            leg.tangent = tangentAlong(leg.curve, 0.0);
            double bottom = ob->outline[0].y;
            for (const Vec2& p : ob->outline) bottom = std::min(bottom, p.y);
            for (const Vec2& p : ob->outline) {
                if (p.y > bottom + 1e-9) continue;
                leg.low = std::min(leg.low, p.x);
                leg.high = std::max(leg.high, p.x);
            }
            legs.push_back(leg);
        }
        if (!ok) continue;
        const bool closed = ring && legs.size() >= 3;

        // The corner between legs i and j: the point, and the direction from it into each wall.
        const auto meeting = [&](std::size_t i, std::size_t j, Vec2& point, Vec2& intoI, Vec2& intoJ, bool& iAtStart) {
            const Leg& a = legs[i];
            const Leg& b = legs[j];
            iAtStart = a.ob->cornerStart && a.ob->cornerStart->opening == b.ob->id;
            const bool jAtStart = b.ob->cornerStart && b.ob->cornerStart->opening == a.ob->id;
            point = pointAlong(a.curve, iAtStart ? 0.0 : a.curve.length);
            intoI = iAtStart ? a.tangent : Vec2{-a.tangent.x, -a.tangent.y};
            intoJ = jAtStart ? b.tangent : Vec2{-b.tangent.x, -b.tangent.y};
        };

        for (double firstSide : {1.0, -1.0}) {
            std::vector<double> sides{firstSide};
            for (std::size_t i = 0; i + 1 < legs.size(); ++i) {
                Vec2 point, intoI, intoJ;
                bool iAtStart = false;
                meeting(i, i + 1, point, intoI, intoJ, iAtStart);
                const Vec2 ri = rightOf(legs[i].tangent);
                const Vec2 rj = rightOf(legs[i + 1].tangent);
                const bool concave = (ri.x * intoJ.x + ri.y * intoJ.y) * sides[i] > 0.0;
                const double towardI = rj.x * intoI.x + rj.y * intoI.y;
                sides.push_back((towardI > 0.0) == concave ? 1.0 : -1.0);
            }
            const auto faceOf = [&](std::size_t i, Vec2 p) {
                const Vec2 r = rightOf(legs[i].tangent);
                const double half = sides[i] * legs[i].thickness / 2.0;
                return Vec2{p.x + r.x * half, p.y + r.y * half};
            };
            const auto mitre = [&](std::size_t i, std::size_t j) {
                Vec2 point, intoI, intoJ;
                bool iAtStart = false;
                meeting(i, j, point, intoI, intoJ, iAtStart);
                const Vec2 pa = faceOf(i, point);
                const Vec2 pb = faceOf(j, point);
                const double d = cross2(intoI, intoJ);
                if (std::fabs(d) < 1e-9) return pa;
                const double s = cross2({pb.x - pa.x, pb.y - pa.y}, intoJ) / d;
                return Vec2{pa.x + intoI.x * s, pa.y + intoI.y * s};
            };
            const auto freeEnd = [&](std::size_t i, bool atStart) {
                const Leg& leg = legs[i];
                const double u = atStart ? leg.opening->offset + leg.low - kSillOverhang : leg.opening->offset + leg.high + kSillOverhang;
                return faceOf(i, pointAlong(leg.curve, u));
            };

            std::vector<Vec2> plan;
            std::size_t faceLeg = 0;
            if (closed) {
                if (sides.size() != legs.size()) continue;
                // The ring only closes when the last leg's side matches the first across their corner.
                Vec2 point, intoI, intoJ;
                bool iAtStart = false;
                meeting(legs.size() - 1, 0, point, intoI, intoJ, iAtStart);
                const Vec2 rl = rightOf(legs.back().tangent);
                const Vec2 r0 = rightOf(legs[0].tangent);
                const bool concave = (rl.x * intoJ.x + rl.y * intoJ.y) * sides.back() > 0.0;
                const double toward = r0.x * intoI.x + r0.y * intoI.y;
                if (((toward > 0.0) == concave ? 1.0 : -1.0) != sides[0]) continue;
                for (std::size_t i = 0; i < legs.size(); ++i) plan.push_back(mitre(i, (i + 1) % legs.size()));
                faceLeg = 1;
            } else {
                Vec2 point, intoI, intoJ;
                bool firstAtStart = false;
                meeting(0, 1, point, intoI, intoJ, firstAtStart);
                plan.push_back(freeEnd(0, !firstAtStart));
                for (std::size_t i = 0; i + 1 < legs.size(); ++i) plan.push_back(mitre(i, i + 1));
                const std::size_t last = legs.size() - 1;
                bool lastAtStart = false;
                meeting(last, last - 1, point, intoI, intoJ, lastAtStart);
                plan.push_back(freeEnd(last, !lastAtStart));
            }
            if (plan.size() < 2) continue;
            // The profile stands out from the face when the face's outward side is to the right of the path.
            const Vec2 run{plan[1].x - plan[0].x, plan[1].y - plan[0].y};
            const Vec2 outward = rightOf(legs[faceLeg].tangent);
            const Vec2 rr = rightOf(run);
            if ((rr.x * outward.x + rr.y * outward.y) * sides[faceLeg] < 0.0) std::reverse(plan.begin(), plan.end());

            double bottom = legs[0].ob->outline[0].y;
            for (const Vec2& p : legs[0].ob->outline) bottom = std::min(bottom, p.y);
            const double z = build.elevation + legs[0].ob->sill + bottom - style.height;
            std::vector<Vec3> path;
            for (const Vec2& p : plan) {
                const Vec2 world = planToWorld(p);
                path.push_back({world.x, world.y, z});
            }
            Sweep s = sweepPath(path, closed, profile, {0.0, 0.0, 1.0});
            if (!s.sections.empty()) sweeps.push_back(std::move(s));
        }
    }
    return sweeps;
}

}

// Sweeps a profile along a path with one up direction.
Sweep sweepPath(const std::vector<Vec3>& path, bool closed, const std::vector<Vec2>& profile, Vec3 up)
{
    return sweepWithUps(path, std::vector<Vec3>(path.size(), up), closed, profile);
}

// Sweeps a profile along a path with an up direction at each point.
Sweep sweepPathWithUps(const std::vector<Vec3>& path, const std::vector<Vec3>& ups, bool closed, const std::vector<Vec2>& profile)
{
    return sweepWithUps(path, ups, closed, profile);
}

// Works out the trim of a floor.
std::vector<TrimBuild> trimBuild(const Floor& floor, const FloorBuild& build, const TrimSettings& settings,
                                 const std::vector<WorldPolygon>& skipAtFloor,
                                 const std::vector<WorldPolygon>& skipAtCeiling, const TrimOptions& options)
{
    std::vector<TrimBuild> out;
    for (TrimKind kind : {TrimKind::Skirting, TrimKind::Cornice, TrimKind::Casing, TrimKind::Sill}) {
        const TrimStyle& style = trimStyle(settings, kind);
        // A casing or sill still gets built when the project has it off and an opening asks for it.
        bool wanted = style.enabled;
        for (const Opening& o : floor.openings) {
            if (kind == TrimKind::Casing && o.trim.casing.value_or(false)) wanted = true;
            if (kind == TrimKind::Sill && o.trim.sill.value_or(false)) wanted = true;
        }
        if (!wanted) continue;
        TrimBuild made;
        made.kind = kind;
        const std::vector<Vec2> profile = bevelledOutline(styleOutline(style, made.profileMissing), options.bevel,
                                                          kind == TrimKind::Skirting, kind == TrimKind::Cornice);
        if (profile.size() < 3) continue;
        if (kind == TrimKind::Casing) made.profileMissing = false;
        switch (kind) {
        case TrimKind::Skirting: made.sweeps = faceTrim(floor, build, settings, kind, profile, skipAtFloor, options); break;
        case TrimKind::Cornice: made.sweeps = faceTrim(floor, build, settings, kind, profile, skipAtCeiling, options); break;
        case TrimKind::Casing: made.sweeps = casingTrim(floor, build, style, made.profileMissing, options.bevel); break;
        case TrimKind::Sill:
            made.sweeps = sillTrim(floor, build, style, profile);
            for (Sweep& sweep : cornerSills(floor, build, style, profile)) made.sweeps.push_back(std::move(sweep));
            break;
        case TrimKind::Railing: break;
        }
        if (!made.sweeps.empty()) out.push_back(std::move(made));
    }
    return out;
}

}
