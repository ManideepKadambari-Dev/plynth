#include "plynth/core/FacadeTrim.h"

#include "plynth/core/Facade.h"
#include "plynth/core/Geometry.h"
#include "plynth/core/TrimProfiles.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/WallSlope.h"

#include "plynth/core/Storeys.h"

#include "commands/CommandSupport.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// A band shorter than this along its path is not built.
constexpr double kMinBandPiece = 0.02;

// A stretch along a wall's centre line.
struct Span {
    double from = 0.0;
    double to = 0.0;
};

// The stretches of a wall where an opening reaches into the band's height range (above the floor's level).
std::vector<Span> openingGaps(const Floor& floor, const Wall& wall, double low, double high)
{
    std::vector<Span> gaps;
    for (const Opening& o : floor.openings) {
        if (o.wall != wall.id) continue;
        if (!(o.sill < high - 1e-9 && o.sill + o.height > low + 1e-9)) continue;
        const double margin = o.surround ? o.surround->width : 0.0;
        const OpeningClear clear = openingClearSpan(floor, o);
        gaps.push_back({clear.from - margin, clear.to + margin});
    }
    return gaps;
}

// The parts of an edge, as fractions of its length, that no gap covers. The edge runs from offset a to offset b
// along the wall.
std::vector<Span> freeSpans(double a, double b, const std::vector<Span>& gaps)
{
    const double length = b - a;
    std::vector<Span> blocked;
    if (std::fabs(length) > 1e-9) {
        for (const Span& g : gaps) {
            double t0 = (g.from - a) / length;
            double t1 = (g.to - a) / length;
            if (t0 > t1) std::swap(t0, t1);
            if (t1 <= 0.0 || t0 >= 1.0) continue;
            blocked.push_back({std::max(t0, 0.0), std::min(t1, 1.0)});
        }
    }
    std::sort(blocked.begin(), blocked.end(), [](const Span& x, const Span& y) { return x.from < y.from; });
    std::vector<Span> kept;
    double cursor = 0.0;
    for (const Span& s : blocked) {
        if (s.from > cursor + 1e-9) kept.push_back({cursor, s.from});
        cursor = std::max(cursor, s.to);
    }
    if (cursor < 1.0 - 1e-9) kept.push_back({cursor, 1.0});
    return kept;
}

// A straight piece of one ring edge that is not cut away.
struct Piece {
    Vec2 a;
    Vec2 b;
    std::size_t edge = 0;
    bool fromStart = true; // it begins where its edge begins
    bool toEnd = true;     // it ends where its edge ends
};

// Says whether piece k carries straight on into the next piece, which must begin the next edge of the ring.
bool carriesOn(const std::vector<Piece>& pieces, std::size_t k, std::size_t edgeCount)
{
    const Piece& p = pieces[k];
    const Piece& q = pieces[(k + 1) % pieces.size()];
    return p.toEnd && q.fromStart && q.edge == (p.edge + 1) % edgeCount;
}

// A run of points along a ring and whether it comes back to its start.
struct Run {
    std::vector<Vec2> points;
    bool closed = false;
};

// Joins the pieces of one ring (in ring order) into runs that carry on from piece to piece.
std::vector<Run> runsOf(const std::vector<Piece>& pieces, std::size_t edgeCount)
{
    std::vector<Run> out;
    const std::size_t m = pieces.size();
    if (m == 0) return out;
    std::vector<bool> next(m);
    bool all = true;
    for (std::size_t k = 0; k < m; ++k) {
        next[k] = carriesOn(pieces, k, edgeCount);
        all = all && next[k];
    }
    if (all) {
        Run run;
        run.closed = true;
        for (const Piece& p : pieces) run.points.push_back(p.a);
        out.push_back(std::move(run));
        return out;
    }
    for (std::size_t k = 0; k < m; ++k) {
        if (next[(k + m - 1) % m]) continue;
        Run run;
        run.points.push_back(pieces[k].a);
        std::size_t j = k;
        while (true) {
            run.points.push_back(pieces[j].b);
            if (!next[j]) break;
            j = (j + 1) % m;
        }
        out.push_back(std::move(run));
    }
    return out;
}

// The length of a run of points.
double lengthOf(const std::vector<Vec2>& points)
{
    double total = 0.0;
    for (std::size_t i = 1; i < points.size(); ++i) total += distance(points[i - 1], points[i]);
    return total;
}

// How far along a wall's centre line a plan position lies. On a straight wall it is not held to the wall's ends, so
// the mitred ends of a face, which run a little past them, still measure true.
double offsetAlong(const WallCurve& curve, Vec2 plan)
{
    if (curve.curved || !(curve.chord > 0.0)) return projectOntoCurve(plan, curve).offset;
    return ((plan.x - curve.from.x) * (curve.to.x - curve.from.x) + (plan.y - curve.from.y) * (curve.to.y - curve.from.y)) /
           curve.chord;
}

// The outline of a registered profile, or the square one when it is not registered.
std::vector<Vec2> profileOutline(const std::string& id, double height, double depth, bool& missing)
{
    const TrimProfile* profile = findTrimProfile(id);
    missing = profile == nullptr;
    if (!profile) profile = findTrimProfile(kSquareProfileId);
    if (!profile) return {};
    return profile->outline(height, depth);
}

// Says whether a world point lies in the floor area of any room of the build.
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

// The world point of an opening's box (u along the wall, v up) on one face, following the wall's curve.
Vec3 faceAt(const Floor& floor, const Wall& wall, const WallCurve& curve, const Opening& opening, double side,
            double foot, double elevation, Vec2 uv)
{
    const double offset = opening.offset + uv.x;
    const Vec2 centre = pointAlong(curve, offset);
    const Vec2 right = rightOf(tangentAlong(curve, offset));
    const double out = faceOffsetAt(floor, wall, side, elevation + opening.sill + uv.y - foot);
    const Vec2 plan{centre.x + right.x * out, centre.y + right.y * out};
    const Vec2 world = planToWorld(plan);
    return {world.x, world.y, elevation + opening.sill + uv.y};
}

// How far the build lifted an opening above its plan sill: the level it stands on (SplitLevels.h), 0 without split levels.
double liftOf(const FloorBuild& build, const Opening& opening)
{
    for (const OpeningBuild& o : build.openings) {
        if (o.id == opening.id) return o.sill - opening.sill;
    }
    return 0.0;
}

// The outward direction of one face of a wall at a distance along it, in world axes.
Vec3 faceNormal(const WallCurve& curve, double offset, double side)
{
    const Vec2 right = planToWorld(rightOf(tangentAlong(curve, offset)));
    return {right.x * side, right.y * side, 0.0};
}

// Where a place u along the wall and w out from its middle line, on one side, lies on the plan.
Vec2 facePoint(const WallCurve& curve, double side, double u, double w)
{
    const double at = std::clamp(u, 0.0, curve.length);
    const Vec2 base = pointAlong(curve, at);
    const Vec2 out = rightOf(tangentAlong(curve, at));
    return {base.x + out.x * side * w, base.y + out.y * side * w};
}

// The footprint between two places along the wall and two distances out from its middle line, cut into pieces that
// follow a curved wall, each a convex ring in world X and Y running anticlockwise.
std::vector<std::vector<Vec2>> footprints(const WallCurve& curve, double side, double back, double front, double from, double to)
{
    int count = 1;
    if (curve.curved) count = arcSegmentCount(curve.radius, std::fabs(curve.sweep) * (to - from) / curve.length);
    std::vector<std::vector<Vec2>> rings;
    for (int k = 0; k < count; ++k) {
        const double a = from + (to - from) * k / count;
        const double b = from + (to - from) * (k + 1) / count;
        std::vector<Vec2> ring;
        for (const Vec2& p : {facePoint(curve, side, a, back), facePoint(curve, side, b, back), facePoint(curve, side, b, front),
                              facePoint(curve, side, a, front)}) {
            ring.push_back(planToWorld(p));
        }
        rings.push_back(partgeometry::anticlockwise(std::move(ring)));
    }
    return rings;
}

// The points of consecutive sections of a sweep taken two at a time, each set the corners of one convex stretch.
std::vector<std::vector<Vec3>> hullsOf(const Sweep& sweep)
{
    std::vector<std::vector<Vec3>> hulls;
    const std::size_t n = sweep.sections.size();
    const std::size_t pairs = sweep.closed ? n : (n > 0 ? n - 1 : 0);
    for (std::size_t k = 0; k < pairs; ++k) {
        std::vector<Vec3> points = sweep.sections[k];
        const std::vector<Vec3>& next = sweep.sections[(k + 1) % n];
        points.insert(points.end(), next.begin(), next.end());
        hulls.push_back(std::move(points));
    }
    return hulls;
}

}

// Checks the values of a band.
Status checkBandValues(const FacadeBand& b, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!detail::isMaterialName(b.profile)) return bad("The band profile \"" + b.profile + "\" is not a valid name.", "profile");
    if (b.height && !inRange(*b.height, 0.0, kMaxBandHeight)) return bad("The band height must be from 0 to 100 metres.", "height");
    if (!inRange(b.profileHeight, kMinBandProfileHeight, kMaxBandProfileHeight)) {
        return bad("The band profile height must be from 0.02 to 2 metres.", "profile_height");
    }
    if (!inRange(b.profileDepth, kMinBandProfileDepth, kMaxBandProfileDepth)) {
        return bad("The band profile depth must be from 0.01 to 1.5 metres.", "profile_depth");
    }
    if (b.material && !detail::isMaterialName(*b.material)) {
        return bad("The material \"" + *b.material + "\" is not a valid name.", "material");
    }
    return {};
}

// Checks the values of a band and that its walls are on the floor.
Status checkBand(const FacadeBand& band, const Floor& floor)
{
    if (Status s = checkBandValues(band, ""); !s.ok()) return s;
    for (const Id& wall : band.walls) {
        if (!findWall(floor, wall)) return fail(ErrorCode::NotFound, "There is no wall " + wall + " on this floor.");
    }
    return {};
}

// Checks the values of the surround of an opening.
Status checkSurroundValues(const OpeningSurround& s, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!inRange(s.depth, kMinSurroundDepth, kMaxSurroundDepth)) return bad("The surround depth must be from 0.01 to 2 metres.", "depth");
    if (!inRange(s.width, kMinSurroundWidth, kMaxSurroundWidth)) return bad("The surround width must be from 0.02 to 2 metres.", "width");
    if (s.profile && !detail::isMaterialName(*s.profile)) {
        return bad("The surround profile \"" + *s.profile + "\" is not a valid name.", "profile");
    }
    if (s.material && !detail::isMaterialName(*s.material)) {
        return bad("The material \"" + *s.material + "\" is not a valid name.", "material");
    }
    return {};
}

// Works out the sweeps of a band along the outside faces of the floor's wall solids.
BandBuild bandBuild(const Floor& floor, const FloorBuild& build, const FacadeBand& band)
{
    BandBuild out;
    for (const Id& id : band.walls) {
        if (!findWall(floor, id)) out.missingWalls.push_back(id);
    }
    const auto wanted = [&](const Id& wall) {
        return band.walls.empty() || std::find(band.walls.begin(), band.walls.end(), wall) != band.walls.end();
    };
    std::vector<Vec2> section =
        profileOutline(band.profile, band.profileHeight, band.profileDepth + kTrimEmbed, out.profileMissing);
    if (section.size() < 3) return out;
    for (Vec2& p : section) p.x -= kTrimEmbed;

    for (const WallSolid& solid : build.wallSolids) {
        double low = solid.height - band.profileHeight;
        if (band.height) low = *band.height;
        else if (band.kind == BandKind::Band) low = floor.ceilingHeight / 2.0;
        const double high = low + band.profileHeight;
        if (low < -1e-9 || solid.height < high - 1e-6) continue;
        const double z = build.elevation + low;

        std::vector<const WallRing*> rings = {&solid.outline};
        for (const WallRing& hole : solid.holes) rings.push_back(&hole);
        for (const WallRing* ring : rings) {
            const std::size_t n = ring->points.size();
            if (n < 3 || ring->edges.size() != n) continue;
            std::vector<Piece> pieces;
            for (std::size_t i = 0; i < n; ++i) {
                const WallEdge& edge = ring->edges[i];
                if (!edge.room.empty() || !edge.side || !wanted(edge.wall)) continue;
                const Wall* wall = findWall(floor, edge.wall);
                if (!wall || wall->kind != WallKind::Solid) continue;
                const WallCurve curve = wallCurve(floor, *wall);
                if (!curve.valid) continue;
                const Vec2 a = ring->points[i];
                const Vec2 b = ring->points[(i + 1) % n];
                const std::vector<Span> gaps = openingGaps(floor, *wall, low, high);
                std::vector<Span> spans = {{0.0, 1.0}};
                if (!gaps.empty()) {
                    const double oa = offsetAlong(curve, worldToPlan(a));
                    const double ob = offsetAlong(curve, worldToPlan(b));
                    spans = freeSpans(oa, ob, gaps);
                }
                for (const Span& s : spans) {
                    Piece piece;
                    piece.a = {a.x + (b.x - a.x) * s.from, a.y + (b.y - a.y) * s.from};
                    piece.b = {a.x + (b.x - a.x) * s.to, a.y + (b.y - a.y) * s.to};
                    piece.edge = i;
                    piece.fromStart = s.from <= 1e-9;
                    piece.toEnd = s.to >= 1.0 - 1e-9;
                    pieces.push_back(piece);
                }
            }
            for (const Run& run : runsOf(pieces, n)) {
                if (lengthOf(run.points) < kMinBandPiece) continue;
                std::vector<Vec3> path;
                for (const Vec2& p : run.points) {
                    const Vec2 lean = slopeAt(build.wallSolids, p);
                    path.push_back({p.x + lean.x * low, p.y + lean.y * low, z});
                }
                Sweep sweep = sweepPath(path, run.closed, section, {0.0, 0.0, 1.0});
                if (!sweep.sections.empty()) out.sweeps.push_back(std::move(sweep));
            }
        }
    }
    return out;
}

// Works out the frame round an opening on one face.
std::optional<SurroundBuild> surroundBuild(const Floor& floor, const FloorBuild& build, const OpeningBuild& built,
                                           const Opening& opening)
{
    if (!opening.surround || built.outline.size() < 3) return std::nullopt;
    const OpeningSurround& s = *opening.surround;
    const Wall* wall = findWall(floor, opening.wall);
    if (!wall) return std::nullopt;
    const WallCurve curve = wallCurve(floor, *wall);
    if (!curve.valid) return std::nullopt;

    SurroundBuild out;
    double side = 1.0;
    if (s.side) {
        side = *s.side == WallSide::Right ? 1.0 : -1.0;
    } else {
        const double reach = built.thickness / 2.0 + kBuildFaceProbe;
        const auto looksIntoRoom = [&](double sign) {
            return inRoom(build, {built.centre.x + built.right.x * sign * reach, built.centre.y + built.right.y * sign * reach});
        };
        if (looksIntoRoom(1.0) && !looksIntoRoom(-1.0)) side = -1.0;
    }
    out.side = side > 0.0 ? WallSide::Right : WallSide::Left;

    std::vector<Vec2> section;
    if (s.profile) {
        section = profileOutline(*s.profile, s.width, s.depth + kTrimEmbed, out.profileMissing);
    } else {
        section = {{0.0, 0.0}, {s.depth + kTrimEmbed, 0.0}, {s.depth + kTrimEmbed, s.width}, {0.0, s.width}};
    }
    if (section.size() < 3) return std::nullopt;
    std::vector<Vec2> swapped;
    for (const Vec2& p : section) swapped.push_back({p.y, p.x - kTrimEmbed});

    const std::vector<Vec2>& outline = built.outline;
    const std::size_t n = outline.size();
    double bottom = outline[0].y;
    for (const Vec2& p : outline) bottom = std::min(bottom, p.y);
    const auto isBottom = [&](std::size_t i) { return outline[i % n].y <= bottom + 1e-9; };
    std::size_t bottomCount = 0;
    for (std::size_t i = 0; i < n; ++i) bottomCount += isBottom(i) ? 1 : 0;

    std::vector<Vec2> uvPath;
    bool closed = false;
    if (s.bottom || bottomCount < 2) {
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
    if (side < 0.0) std::reverse(uvPath.begin(), uvPath.end());

    std::vector<Vec3> path;
    std::vector<Vec3> ups;
    for (const Vec2& uv : uvPath) {
        path.push_back(faceAt(floor, *wall, curve, opening, side, build.elevation, build.elevation + liftOf(build, opening), uv));
        ups.push_back(faceNormal(curve, opening.offset + uv.x, side));
    }
    Sweep sweep = sweepPathWithUps(path, ups, closed, swapped);
    if (sweep.sections.empty()) return std::nullopt;
    if (s.depth > kMinFrameCollisionDepth) out.hulls = hullsOf(sweep);
    out.sweeps.push_back(std::move(sweep));
    return out;
}

// Checks the values of a frame.
Status checkFrameValues(const FacadeFrame& f, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (!std::isfinite(f.start) || f.start < -1e-9) return bad("The frame start must be zero or more.", "start");
    if (!std::isfinite(f.end) || !(f.end > f.start + 1e-9)) return bad("The frame end must be past its start.", "end");
    if (!inRange(f.depth, kMinFrameDepth, kMaxFrameDepth)) return bad("The frame depth must be from 0.01 to 3 metres.", "depth");
    if (!inRange(f.thickness, kMinFrameThickness, kMaxFrameThickness)) {
        return bad("The frame thickness must be from 0.02 to 2 metres.", "thickness");
    }
    if (f.material && !detail::isMaterialName(*f.material)) return bad("The material \"" + *f.material + "\" is not a valid name.", "material");
    return {};
}

// Checks the values of a frame against the plan.
Status checkFrame(const Plan& plan, const FacadeFrame& frame)
{
    if (Status s = checkFrameValues(frame, ""); !s.ok()) return s;
    for (const Id* id : {&frame.fromFloor, &frame.toFloor}) {
        if (!findFloor(plan, *id)) return fail(ErrorCode::NotFound, "There is no floor " + *id + ".");
    }
    if (*floorIndex(plan, frame.fromFloor) > *floorIndex(plan, frame.toFloor)) {
        return fail(ErrorCode::InvalidValue, "The lowest floor of a frame must not be above its highest floor.");
    }
    const Floor* floor = findFloor(plan, frame.fromFloor);
    if (!findWall(*floor, frame.wall)) return fail(ErrorCode::NotFound, "There is no wall " + frame.wall + " on floor " + frame.fromFloor + ".");
    return {};
}

// Works out the boxes of a frame on the face of its wall.
FrameBuild frameBuild(const Plan& plan, const std::vector<FloorBuild>& floors, const std::vector<double>& levels,
                      const FacadeFrame& f)
{
    FrameBuild out;
    const std::optional<std::size_t> from = floorIndex(plan, f.fromFloor);
    const std::optional<std::size_t> to = floorIndex(plan, f.toFloor);
    if (!from || !to || *from > *to || *to >= levels.size()) {
        out.code = "frame_floor_missing";
        out.message = "Frame " + f.id + " names floors that are not in the plan or are in the wrong order, so it is left out.";
        return out;
    }
    const Floor& floor = plan.floors[*from];
    const Wall* wall = findWall(floor, f.wall);
    const WallCurve curve = wall ? wallCurve(floor, *wall) : WallCurve{};
    if (!wall || !curve.valid) {
        out.code = "frame_wall_missing";
        out.message = "The wall " + f.wall + " of frame " + f.id + " is not on floor " + f.fromFloor + ", so the frame is left out.";
        return out;
    }
    if (wallIsSloped(*wall)) {
        out.code = "frame_on_sloped_wall";
        out.message = "Frame " + f.id + " stands on wall " + f.wall + ", which leans or has a batter, so it is left out.";
        return out;
    }
    const double s0 = std::max(0.0, f.start);
    const double s1 = std::min(curve.length, f.end);
    out.cut = s0 > f.start + 1e-9 || s1 < f.end - 1e-9;
    if (!(s1 > s0 + 0.05)) {
        out.code = "frame_outside_wall";
        out.message = "Frame " + f.id + " lies off wall " + f.wall + ", so it is left out.";
        return out;
    }
    if (out.cut) {
        out.code = "frame_outside_wall";
        out.message = "Frame " + f.id + " reaches past the end of wall " + f.wall + ", so it is cut to fit.";
    }

    double side = 1.0;
    if (f.side) {
        side = *f.side == WallSide::Right ? 1.0 : -1.0;
    } else if (*from < floors.size()) {
        const double mid = (s0 + s1) / 2.0;
        const Vec2 centre = pointAlong(curve, mid);
        const Vec2 right = rightOf(tangentAlong(curve, mid));
        const double reach = wall->thickness / 2.0 + kBuildFaceProbe;
        const auto looksIntoRoom = [&](double sign) {
            return inRoom(floors[*from], planToWorld({centre.x + right.x * sign * reach, centre.y + right.y * sign * reach}));
        };
        if (looksIntoRoom(1.0) && !looksIntoRoom(-1.0)) side = -1.0;
    }
    {
        const Vec2 right = rightOf(tangentAlong(curve, (s0 + s1) / 2.0));
        out.outward = planToWorld({right.x * side, right.y * side});
    }

    const double zb = levels[*from];
    const double zt = levels[*to] + floorRise(plan.floors[*to]);
    const double back = wall->thickness / 2.0 - kTrimEmbed;
    const double front = wall->thickness / 2.0 + f.depth;
    const double t = std::min(f.thickness, (s1 - s0) / 2.0);
    const bool shallow = !(f.depth > kMinFrameCollisionDepth);
    const auto add = [&](double a, double b, double low, double high) {
        if (!(b > a + 1e-9) || !(high > low + 1e-9)) return;
        for (std::vector<Vec2>& ring : footprints(curve, side, back, front, a, b)) {
            if (!shallow) out.collision.push_back({ring, low, high});
            PartPrism prism;
            prism.outline = std::move(ring);
            prism.bottom = low;
            prism.top = high;
            out.prisms.push_back(std::move(prism));
        }
    };
    add(s0, s0 + t, zb, zt);
    add(s1 - t, s1, zb, zt);
    const double beam = std::min(f.thickness, (zt - zb) / 2.0);
    if (f.top) add(s0 + t, s1 - t, zt - beam, zt);
    if (f.bottom) add(s0 + t, s1 - t, zb, zb + beam);
    return out;
}

}
