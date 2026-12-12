#include "plynth/core/Awnings.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/WallGeometry.h"

#include "parts/PartAssetBoxes.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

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

Vec3 minus(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

double dot3(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The area vector of a ring of points (Newell), pointing the way the ring turns anticlockwise.
Vec3 turning(const std::vector<Vec3>& ring)
{
    Vec3 sum;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        sum.x += (a.y - b.y) * (a.z + b.z);
        sum.y += (a.z - b.z) * (a.x + b.x);
        sum.z += (a.x - b.x) * (a.y + b.y);
    }
    return sum;
}

// One face turned so that it looks the way wanted points.
PartFace faceToward(std::vector<Vec3> ring, const Vec3& wanted, const std::string& slot)
{
    if (dot3(turning(ring), wanted) < 0.0) std::reverse(ring.begin(), ring.end());
    PartFace face;
    face.outline = std::move(ring);
    face.slot = slot;
    return face;
}

// A straight run of an awning: where it starts and ends on the plan and which way is out from the wall.
struct Run {
    Vec2 from;
    Vec2 to;
    Vec2 out;
    // The way out at each end, scaled so the runs on either side of a joint meet on the bisector: a step of d out
    // from the wall moves the point by d times this vector, however sharp the bend.
    Vec2 outFrom;
    Vec2 outTo;
};

// The mitre vector at a joint between two runs whose outward directions are a and b.
Vec2 mitreOf(Vec2 a, Vec2 b)
{
    constexpr double kLeast = 0.2; // a bend sharper than about 130 degrees is not followed any further
    const double scale = std::max(1.0 + a.x * b.x + a.y * b.y, kLeast);
    return {(a.x + b.x) / scale, (a.y + b.y) / scale};
}

// Makes the awning of one floor into one part each.
class AwningParts final : public PartMaker {
public:
    std::string_view id() const override { return "awnings"; }
    int order() const override { return 36; }
    std::vector<std::string> kinds() const override { return {"awning"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each awning of the floor that has a wall and a range left on it.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Awning& awning : floor.awnings) {
            const Wall* wall = findWall(floor, awning.wall);
            const WallCurve curve = wall ? wallCurve(floor, *wall) : WallCurve{};
            if (!wall || !curve.valid || !(curve.length > 0.0)) {
                out.problems.push_back(problem("awning_wall_missing",
                                               "The wall " + awning.wall + " of awning " + awning.id + " is gone, so it is left out.",
                                               floor, awning));
                continue;
            }
            const AwningRange range = awningRange(awning, curve.length);
            if (range.cut) {
                out.problems.push_back(problem("awning_outside_wall",
                                               range.empty() ? "Awning " + awning.id + " has no room on wall " + wall->id + ", so it is left out."
                                                             : "Awning " + awning.id + " reaches past the end of wall " + wall->id +
                                                                   ", so it is cut to fit.",
                                               floor, awning));
            }
            if (range.empty()) continue;
            const AwningStyle* style = findAwningStyle(awning.style);
            if (!style) {
                out.problems.push_back(problem("awning_style_unknown",
                                               "Awning " + awning.id + " has the style " + awning.style + ", which is not known, so the sloped style is built.",
                                               floor, awning));
                style = findAwningStyle("sloped");
            }
            if (!style) continue;
            BuildPart part = makePart(*input.project, floor, *wall, curve, awning, range, *style, elevation);
            if (awning.asset) {
                const double side = awning.side == WallSide::Right ? 1.0 : -1.0;
                const std::vector<PartAssetTarget> boxes = runBoxes(part, runs(curve, side, range));
                if (!partassets::takeFit(fitPartAsset(input, awning.id, "awning", "awning", awning.asset, PartAssetFit::Box, boxes), out)) {
                    continue;
                }
            }
            out.parts.push_back(std::move(part));
        }
        return out;
    }

private:
    // A warning about one awning.
    static BuildProblem problem(const char* code, std::string message, const Floor& floor, const Awning& awning)
    {
        BuildProblem p;
        p.code = code;
        p.severity = BuildSeverity::Warning;
        p.message = std::move(message);
        p.floor = floor.id;
        p.object = awning.id;
        return p;
    }

    // The straight runs the awning is cut into: one on a straight wall, a few chords on a curved one.
    static std::vector<Run> runs(const WallCurve& curve, double side, const AwningRange& range)
    {
        int count = 1;
        if (curve.curved) count = arcSegmentCount(curve.radius, std::fabs(curve.sweep) * (range.to - range.from) / curve.length);
        std::vector<Run> out;
        for (int k = 0; k < count; ++k) {
            const double a = range.from + (range.to - range.from) * k / count;
            const double b = range.from + (range.to - range.from) * (k + 1) / count;
            Run run;
            run.from = pointAlong(curve, a);
            run.to = pointAlong(curve, b);
            const double length = std::hypot(run.to.x - run.from.x, run.to.y - run.from.y);
            if (length <= 1e-9) continue;
            const Vec2 tangent{(run.to.x - run.from.x) / length, (run.to.y - run.from.y) / length};
            const Vec2 right = rightOf(tangent);
            run.out = {right.x * side, right.y * side};
            run.outFrom = run.out;
            run.outTo = run.out;
            out.push_back(run);
        }
        for (std::size_t k = 0; k + 1 < out.size(); ++k) {
            const Vec2 joint = mitreOf(out[k].out, out[k + 1].out);
            out[k].outTo = joint;
            out[k + 1].outFrom = joint;
        }
        return out;
    }

    // One box for each run of an awning's part: the part's corners that lie along the run, its front out from the wall.
    static std::vector<PartAssetTarget> runBoxes(const BuildPart& part, const std::vector<Run>& all)
    {
        const std::vector<Vec3> points = partassets::partPoints(part);
        std::vector<PartAssetTarget> out;
        for (const Run& run : all) {
            const Vec2 a = planToWorld(run.from);
            const Vec2 b = planToWorld(run.to);
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            if (!(length > 1e-9)) continue;
            const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
            std::vector<Vec3> near;
            for (const Vec3& p : points) {
                const double s = (p.x - a.x) * d.x + (p.y - a.y) * d.y;
                if (s >= -1e-6 && s <= length + 1e-6) near.push_back(p);
            }
            if (near.empty()) continue;
            out.push_back(partassets::boxAround(near, {run.out.x, -run.out.y}));
        }
        return out;
    }

    // The world point of a plan point moved along a vector by a distance and up to a height.
    static Vec3 world(Vec2 base, Vec2 out, double distance, double z)
    {
        const Vec2 w = planToWorld({base.x + out.x * distance, base.y + out.y * distance});
        return {w.x, w.y, z};
    }

    // Adds the closed solid of one piece between two plan points, which lie on the wall's centre line.
    static void extrude(BuildPart& part, const AwningPiece& piece, Vec2 from, Vec2 to, Vec2 outFrom, Vec2 outTo, Vec2 out,
                        double half, double elevation, const std::string& slot)
    {
        const std::size_t n = piece.section.size();
        if (n < 3) return;
        const auto at = [&](Vec2 base, Vec2 way, std::size_t i) {
            return world(base, way, half + piece.section[i].first, elevation + piece.section[i].second);
        };
        const Vec3 along = minus(world(to, out, 0.0, 0.0), world(from, out, 0.0, 0.0));
        const Vec3 away = minus(world({from.x + out.x, from.y + out.y}, out, 0.0, 0.0), world(from, out, 0.0, 0.0));
        std::vector<Vec3> start;
        std::vector<Vec3> end;
        for (std::size_t i = 0; i < n; ++i) {
            start.push_back(at(from, outFrom, i));
            end.push_back(at(to, outTo, i));
        }
        part.faces.push_back(faceToward(start, {-along.x, -along.y, -along.z}, slot));
        part.faces.push_back(faceToward(end, along, slot));
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            const double dx = piece.section[j].first - piece.section[i].first;
            const double dy = piece.section[j].second - piece.section[i].second;
            if (std::hypot(dx, dy) <= 1e-9) continue;
            const Vec3 wanted{away.x * dy, away.y * dy, -dx};
            part.faces.push_back(faceToward({start[i], end[i], end[j], start[j]}, wanted, slot));
        }
    }

    // The part of one awning: every piece of the style along every run.
    static BuildPart makePart(const Project& project, const Floor& floor, const Wall& wall, const WallCurve& curve,
                              const Awning& awning, const AwningRange& range, const AwningStyle& style, double elevation)
    {
        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(awning.id) + "_Awning";
        part.kind = "awning";
        part.id = awning.id;
        part.bevel = false;
        const std::string fabric = partSlot("Awning", "Awning", awning.material).slot;
        const std::string frame = partSlot(project, Surface::Frame, awning.frameMaterial).slot;
        const double half = wall.thickness / 2.0;
        const double side = awning.side == WallSide::Right ? 1.0 : -1.0;
        const std::vector<Run> all = runs(curve, side, range);
        for (const AwningPiece& piece : style.pieces(awning)) {
            const std::string& slot = piece.surface == AwningSurface::Fabric ? fabric : frame;
            for (std::size_t k = 0; k < all.size(); ++k) {
                const Run& run = all[k];
                if (!piece.atEnds) {
                    extrude(part, piece, run.from, run.to, run.outFrom, run.outTo, run.out, half, elevation, slot);
                    continue;
                }
                const double length = std::hypot(run.to.x - run.from.x, run.to.y - run.from.y);
                const double thick = std::min(kAwningEndThickness, length / 2.0);
                const Vec2 dir{(run.to.x - run.from.x) / length, (run.to.y - run.from.y) / length};
                if (k == 0) {
                    extrude(part, piece, run.from, {run.from.x + dir.x * thick, run.from.y + dir.y * thick}, run.outFrom, run.out, run.out, half,
                            elevation, slot);
                }
                if (k + 1 == all.size()) {
                    extrude(part, piece, {run.to.x - dir.x * thick, run.to.y - dir.y * thick}, run.to, run.out, run.outTo, run.out, half,
                            elevation, slot);
                }
            }
        }
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<AwningParts>());

}

}
