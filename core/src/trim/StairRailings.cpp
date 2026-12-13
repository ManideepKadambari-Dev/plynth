#include "plynth/core/StairRailings.h"

#include "plynth/core/Stairs.h"
#include "plynth/core/TrimProfiles.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace plynth {

namespace {

// The middle of an outline.
Vec2 centroidOf(const std::vector<Vec2>& points)
{
    Vec2 c;
    for (const Vec2& p : points) {
        c.x += p.x;
        c.y += p.y;
    }
    if (!points.empty()) {
        c.x /= static_cast<double>(points.size());
        c.y /= static_cast<double>(points.size());
    }
    return c;
}

// The place on a polyline nearest a position, with the unit direction of the polyline there.
struct OnLine {
    Vec2 position;
    Vec2 direction{1.0, 0.0};
};

// Finds the place on a polyline nearest a position.
OnLine nearestOn(const std::vector<Vec2>& line, Vec2 p)
{
    OnLine best;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const SegmentProjection s = projectOntoSegment(p, line[i], line[i + 1]);
        const double len = distance(line[i], line[i + 1]);
        if (s.distance < bestDistance && len > 1e-9) {
            bestDistance = s.distance;
            best.position = s.position;
            best.direction = {(line[i + 1].x - line[i].x) / len, (line[i + 1].y - line[i].y) / len};
        }
    }
    return best;
}

// The unit direction from one point to another.
Vec2 unitFrom(Vec2 a, Vec2 b)
{
    const double len = distance(a, b);
    return len > 1e-12 ? Vec2{(b.x - a.x) / len, (b.y - a.y) / len} : Vec2{1.0, 0.0};
}

// Says whether a plan position is within the gap of a wall's face on a floor.
bool nearWall(const Floor& floor, Vec2 p)
{
    for (const Wall& wall : floor.walls) {
        const WallCurve curve = wallCurve(floor, wall);
        if (!curve.valid) continue;
        if (projectOntoCurve(p, curve).distance < wall.thickness / 2.0 + kRailingWallGap) return true;
    }
    return false;
}

// The railing profile centred on its path, and whether it was missing.
std::vector<Vec2> railProfile(const TrimStyle& style, bool& missing)
{
    const TrimProfile* profile = findTrimProfile(style.profile);
    missing = profile == nullptr;
    if (!profile) profile = findTrimProfile(kSquareProfileId);
    if (!profile) return {};
    std::vector<Vec2> out = profile->outline(style.height, style.depth);
    for (Vec2& p : out) {
        p.x -= style.depth / 2.0;
        p.y -= style.height / 2.0;
    }
    return out;
}

// The horizontal direction of a path at a segment, turned toward the first segment when it runs straight up.
Vec3 runDirection(const std::vector<Vec3>& path, std::size_t segment)
{
    const std::size_t i = std::min(segment, path.size() - 2);
    const double dx = path[i + 1].x - path[i].x;
    const double dy = path[i + 1].y - path[i].y;
    const double len = std::hypot(dx, dy);
    return len > 1e-9 ? Vec3{dx / len, dy / len, 0.0} : Vec3{1.0, 0.0, 0.0};
}

// Adds a rail along a world path and its posts. With postsAtVertices the posts stand at every path point (the
// middle of a tread) on the surface railHeight below it, with more between points further apart than
// kMaxPostSpacing standing on the lower of the two surfaces; otherwise they stand at most kMaxPostSpacing apart
// along the path. Each post is turned with the run it stands on. One collision piece per segment from the surface
// to the rail.
void addRail(StairRailing& out, const std::vector<Vec3>& path, const std::vector<Vec2>& profile, const TrimStyle& style,
             double railHeight, bool postsAtVertices = false)
{
    if (path.size() < 2) return;
    Sweep rail = sweepPath(path, false, profile, {0.0, 0.0, 1.0});
    if (rail.sections.empty()) return;
    out.sweeps.push_back(std::move(rail));

    struct Post {
        Vec3 top;
        double foot;
        Vec3 run;
    };
    std::vector<Post> posts;
    if (postsAtVertices) {
        for (std::size_t i = 0; i < path.size(); ++i) {
            const Vec3 run = runDirection(path, i);
            if (!posts.empty() && std::hypot(path[i].x - posts.back().top.x, path[i].y - posts.back().top.y) < 1e-6) continue;
            if (!posts.empty()) {
                const Vec3 from = posts.back().top;
                const double len = std::hypot(path[i].x - from.x, path[i].y - from.y);
                const int extra = std::max(1, static_cast<int>(std::ceil(len / kMaxPostSpacing - 1e-9))) - 1;
                const double lower = std::min(posts.back().foot, path[i].z - railHeight);
                for (int k = 1; k <= extra; ++k) {
                    const double t = static_cast<double>(k) / (extra + 1);
                    const Vec3 top{from.x + (path[i].x - from.x) * t, from.y + (path[i].y - from.y) * t,
                                   from.z + (path[i].z - from.z) * t};
                    posts.push_back({top, lower, run});
                }
            }
            posts.push_back({path[i], path[i].z - railHeight, run});
        }
    } else {
        std::vector<double> along = {0.0};
        for (std::size_t i = 1; i < path.size(); ++i) {
            along.push_back(along.back() + std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y));
        }
        const double total = along.back();
        const int count = std::max(1, static_cast<int>(std::ceil(total / kMaxPostSpacing - 1e-9)));
        for (int k = 0; k <= count; ++k) {
            const double at = total * k / count;
            std::size_t i = 1;
            while (i + 1 < path.size() && along[i] < at) ++i;
            const double span = along[i] - along[i - 1];
            const double t = span > 1e-12 ? (at - along[i - 1]) / span : 0.0;
            const Vec3 top{path[i - 1].x + (path[i].x - path[i - 1].x) * t, path[i - 1].y + (path[i].y - path[i - 1].y) * t,
                           path[i - 1].z + (path[i].z - path[i - 1].z) * t};
            posts.push_back({top, top.z - railHeight, runDirection(path, i - 1)});
        }
    }
    for (const Post& p : posts) {
        const Vec3 bottom{p.top.x, p.top.y, p.foot};
        const Vec3 below{p.top.x, p.top.y, p.top.z - style.height / 2.0};
        Sweep post = sweepPath({bottom, below}, false, profile, p.run);
        if (!post.sections.empty()) out.sweeps.push_back(std::move(post));
    }

    const double half = std::max(style.depth, 0.02) / 2.0;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        const Vec3 a = path[i];
        const Vec3 b = path[i + 1];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        if (len < 1e-3) continue;
        const Vec2 n{-(b.y - a.y) / len * half, (b.x - a.x) / len * half};
        CollisionPiece piece;
        piece.outline = {{a.x - n.x, a.y - n.y}, {b.x - n.x, b.y - n.y}, {b.x + n.x, b.y + n.y}, {a.x + n.x, a.y + n.y}};
        if (signedArea(piece.outline) < 0.0) std::reverse(piece.outline.begin(), piece.outline.end());
        piece.bottom = std::min(a.z, b.z) - railHeight;
        piece.top = std::max(a.z, b.z);
        out.collision.push_back(std::move(piece));
    }
}

// Says whether a point of a stair rail would run into a guard: within the profile's depth and a centimetre of the
// hole's edge the guard stands on, and above the floor the guard stands on less half the profile's height. The guard's
// paths run half the profile's depth outside that edge, so the reach counts from there.
bool intoGuard(Vec3 p, const std::vector<std::vector<Vec3>>& guards, const TrimStyle& style, double railHeight)
{
    for (const std::vector<Vec3>& guard : guards) {
        for (std::size_t i = 0; i + 1 < guard.size(); ++i) {
            const double floorLevel = guard[i].z - railHeight;
            if (p.z + style.height / 2.0 <= floorLevel) continue;
            const SegmentProjection s = projectOntoSegment({p.x, p.y}, {guard[i].x, guard[i].y}, {guard[i + 1].x, guard[i + 1].y});
            if (s.distance < style.depth * 1.5 + 0.01) return true;
        }
    }
    return false;
}

// A stair rail's path up to where it would first run into a guard; the whole path when it never does.
std::vector<Vec3> beforeGuard(const std::vector<Vec3>& path, const std::vector<std::vector<Vec3>>& guards,
                              const TrimStyle& style, double railHeight)
{
    if (guards.empty() || path.empty() || intoGuard(path.front(), guards, style, railHeight)) {
        return guards.empty() ? path : std::vector<Vec3>{};
    }
    std::vector<Vec3> out{path.front()};
    for (std::size_t i = 1; i < path.size(); ++i) {
        const Vec3 a = path[i - 1];
        const Vec3 b = path[i];
        if (!intoGuard(b, guards, style, railHeight)) {
            out.push_back(b);
            continue;
        }
        double low = 0.0, high = 1.0;
        for (int k = 0; k < 30; ++k) {
            const double t = (low + high) / 2.0;
            const Vec3 m{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            (intoGuard(m, guards, style, railHeight) ? high : low) = t;
        }
        out.push_back({a.x + (b.x - a.x) * low, a.y + (b.y - a.y) * low, a.z + (b.z - a.z) * low});
        break;
    }
    return out;
}

// The railings of one stair along its open sides.
StairRailing stairSides(const Floor& floor, const Stair& stair, const StairLayout& layout, double elevation,
                        const TrimSettings& settings, const std::vector<Vec2>& profile,
                        const std::vector<std::vector<Vec3>>& guards)
{
    StairRailing out;
    out.stair = stair.id;
    out.floor = floor.id;
    out.kind = "railing";
    if (layout.walkLine.size() < 2 || layout.steps.empty()) return out;

    std::vector<const StairStep*> steps;
    Vec2 column;
    bool hasColumn = false;
    for (const StairStep& s : layout.steps) {
        if (s.bottom < 0.0) continue; // the start landing is below the floor's level and has no railing
        if (s.part == StairPart::Column) {
            column = centroidOf(s.outline);
            hasColumn = true;
        } else {
            steps.push_back(&s);
        }
    }
    if (steps.empty()) return out;
    const double reach = stair.width / 2.0 - kStairSideOffset;
    std::vector<std::vector<Vec3>> sides;
    std::vector<double> fromColumn;
    for (double side : {1.0, -1.0}) {
        std::vector<Vec3> path;
        std::vector<Vec2> planPoints;
        double far = 0.0;
        auto addPoint = [&](Vec2 p, double top) {
            planPoints.push_back(p);
            const Vec2 w = planToWorld(p);
            path.push_back({w.x, w.y, elevation + top + settings.railingHeight});
            if (hasColumn) far += distance(p, column);
        };
        auto add = [&](Vec2 at, Vec2 direction, double top) {
            const Vec2 r = rightOf(direction);
            addPoint({at.x + r.x * side * reach, at.y + r.y * side * reach}, top);
        };
        add(layout.walkLine.front(), nearestOn(layout.walkLine, layout.walkLine.front()).direction,
            stairStepTopAt(*steps.front(), layout.walkLine.front()));
        for (const StairStep* s : steps) {
            if (s->part == StairPart::Landing) {
                bool turned = false;
                for (std::size_t i = 1; i + 1 < layout.walkLine.size(); ++i) {
                    if (!insidePolygon(layout.walkLine[i], s->outline)) continue;
                    const Vec2 r0 = rightOf(unitFrom(layout.walkLine[i - 1], layout.walkLine[i]));
                    const Vec2 r1 = rightOf(unitFrom(layout.walkLine[i], layout.walkLine[i + 1]));
                    const double k = 1.0 + r0.x * r1.x + r0.y * r1.y;
                    if (k < 1e-6) continue;
                    const Vec2 miter{(r0.x + r1.x) / k, (r0.y + r1.y) / k};
                    const Vec2 c = layout.walkLine[i];
                    addPoint({c.x + miter.x * side * reach, c.y + miter.y * side * reach},
                             stairStepTopAt(*s, c));
                    turned = true;
                }
                if (turned) continue;
            }
            const OnLine on = nearestOn(layout.walkLine, centroidOf(s->outline));
            add(on.position, on.direction, stairStepTopAt(*s, on.position));
        }
        add(layout.walkLine.back(), nearestOn(layout.walkLine, layout.walkLine.back()).direction, layout.rise);
        const auto nearCount = std::count_if(planPoints.begin(), planPoints.end(), [&](Vec2 p) { return nearWall(floor, p); });
        if (static_cast<std::size_t>(nearCount) * 2 > planPoints.size()) path.clear();
        sides.push_back(std::move(path));
        fromColumn.push_back(far);
    }
    for (std::size_t i = 0; i < sides.size(); ++i) {
        if (hasColumn && fromColumn[i] < fromColumn[1 - i]) continue;
        // Near the top the rail would run along the guard round the hole above, a few centimetres from it at its
        // height; it stops there and the guard carries on.
        std::vector<Vec3> kept = beforeGuard(sides[i], guards, settings.railing, settings.railingHeight);
        // A cut end between two tread points stands its post on the tread it is over, like every other post.
        if (kept.size() >= 2) {
            Vec3& end = kept.back();
            const bool atVertex = std::any_of(sides[i].begin(), sides[i].end(), [&](const Vec3& v) {
                return std::hypot(v.x - end.x, v.y - end.y) < 1e-6;
            });
            if (!atVertex) {
                const Vec2 plan = worldToPlan({end.x, end.y});
                for (const StairStep* s : steps) {
                    if (insidePolygon(plan, s->outline)) {
                        end.z = elevation + stairStepTopAt(*s, plan) + settings.railingHeight;
                        break;
                    }
                }
            }
        }
        addRail(out, kept, profile, settings.railing, settings.railingHeight, true);
    }
    return out;
}

// A closed ring moved out from its inside by an amount, each corner on the mitre of its two edges.
std::vector<Vec2> outsetRing(const std::vector<Vec2>& ring, double amount)
{
    const std::size_t n = ring.size();
    std::vector<Vec2> out = ring;
    if (n < 3 || amount <= 0.0) return out;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 prev = ring[(i + n - 1) % n];
        const Vec2 next = ring[(i + 1) % n];
        const Vec2 n0 = rightOf(unitFrom(prev, ring[i]));
        const Vec2 n1 = rightOf(unitFrom(ring[i], next));
        const double k = 1.0 + n0.x * n1.x + n0.y * n1.y;
        Vec2 m = k > 1e-6 ? Vec2{(n0.x + n1.x) / k, (n0.y + n1.y) / k} : n0;
        const Vec2 probe{ring[i].x + m.x * 1e-3, ring[i].y + m.y * 1e-3};
        if (insidePolygon(probe, ring)) m = {-m.x, -m.y};
        out[i] = {ring[i].x + m.x * amount, ring[i].y + m.y * amount};
    }
    return out;
}

// The guard round a stair's hole on the floor above, open at the edge nearest the arrival point.
StairRailing stairGuard(const Floor& above, const Stair& stair, const StairLayout& layout, double elevation,
                        const TrimSettings& settings, const std::vector<Vec2>& profile, std::vector<std::vector<Vec3>>& paths)
{
    StairRailing out;
    out.stair = stair.id;
    out.floor = above.id;
    out.kind = "guard";
    const std::vector<Vec2>& hole = layout.footprint;
    const std::size_t n = hole.size();
    if (n < 3) return out;
    std::size_t open = 0;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < n; ++i) {
        const double d = projectOntoSegment(layout.arrival, hole[i], hole[(i + 1) % n]).distance;
        if (d < best) {
            best = d;
            open = i;
        }
    }
    const std::vector<Vec2> railLine = outsetRing(hole, std::max(settings.railing.depth, 0.0) / 2.0);
    std::vector<Vec3> path;
    auto flush = [&]() {
        if (path.size() >= 2) paths.push_back(path);
        addRail(out, path, profile, settings.railing, settings.railingHeight);
        path.clear();
    };
    for (std::size_t step = 1; step < n; ++step) {
        const std::size_t i = (open + step) % n;
        const Vec2 a = hole[i];
        const Vec2 b = hole[(i + 1) % n];
        const Vec2 middle{(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
        if (nearWall(above, middle)) {
            flush();
            continue;
        }
        const double z = elevation + settings.railingHeight;
        const Vec2 wa = planToWorld(railLine[i]);
        const Vec2 wb = planToWorld(railLine[(i + 1) % n]);
        if (path.empty()) path.push_back({wa.x, wa.y, z});
        path.push_back({wb.x, wb.y, z});
    }
    flush();
    return out;
}

}

// The side railings of a stair from a layout, for callers that work from a layout they built.
StairRailing stairSideRailing(const Floor& floor, const Stair& stair, const StairLayout& layout, double elevation,
                              const TrimSettings& settings)
{
    bool missing = false;
    const std::vector<Vec2> profile = railProfile(settings.railing, missing);
    StairRailing out = stairSides(floor, stair, layout, elevation, settings, profile, {});
    out.profileMissing = missing;
    return out;
}

// The object name of a railing.
std::string railingObjectName(const StairRailing& railing)
{
    return railing.floor + "_" + railing.stair + (railing.kind == "guard" ? "_Guard" : "_Railing");
}

// The railings and guards of every stair of a plan.
std::vector<StairRailing> stairRailings(const Plan& plan, const TrimSettings& settings, const std::vector<double>& elevations)
{
    std::vector<StairRailing> out;
    if (!settings.railing.enabled) return out;
    bool missing = false;
    const std::vector<Vec2> profile = railProfile(settings.railing, missing);
    if (profile.size() < 3) return out;
    for (std::size_t i = 0; i < plan.floors.size() && i < elevations.size(); ++i) {
        const Floor& floor = plan.floors[i];
        for (const Stair& stair : floor.stairs) {
            if (!stair.railing) continue;
            const StairLayout layout = stairLayout(plan, floor, stair);
            if (!layout.status.ok()) continue;
            // The guard is worked out first, so the stair's own rails can stop where they would run into it.
            const Floor* above = findFloor(plan, layout.toFloor);
            const auto upper = floorIndex(plan, layout.toFloor);
            std::vector<std::vector<Vec3>> guardPaths;
            std::optional<StairRailing> guard;
            if (above && upper && *upper < elevations.size()) {
                guard = stairGuard(*above, stair, layout, elevations[*upper], settings, profile, guardPaths);
                guard->profileMissing = missing;
            }
            if (!stair.asset) {
                StairRailing sides =
                    stairSides(floor, stair, layout, elevations[i] + layout.startLevel, settings, profile, guardPaths);
                sides.profileMissing = missing;
                if (!sides.sweeps.empty()) out.push_back(std::move(sides));
            }
            if (guard && !guard->sweeps.empty()) out.push_back(std::move(*guard));
        }
    }
    return out;
}

}
