#include "plynth/core/BayWindows.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/WallGeometry.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

// How far a bay window's roof may stand into the roof above it before it is flattened, in metres.
constexpr double kBayRoofClear = 1e-3;
constexpr double kEdgeTolerance = 1e-4; // metres within which a point counts as on the edge of a roof

// How deep the frame rails are across the glass line, and how thick a pane is.
constexpr double kRailDepth = 0.07;
constexpr double kPaneThickness = 0.01;
// How thick the seat board is.
constexpr double kSeatThickness = 0.03;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Small sums of plan vectors.
Vec2 plus(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 times(Vec2 a, double k) { return {a.x * k, a.y * k}; }
double dot2(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }

// A plan vector made one long; zero stays zero.
Vec2 unit2(Vec2 a)
{
    const double n = std::hypot(a.x, a.y);
    return n > 1e-12 ? Vec2{a.x / n, a.y / n} : Vec2{};
}

// The direction a quarter turn to the left of a direction in the bay's frame.
Vec2 leftOf(Vec2 d)
{
    return {-d.y, d.x};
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

// The height of the underside of the roofs over a point seen from above, the lowest where several lie over it.
// Empty where no roof is over the point.
std::optional<double> undersideAt(const std::vector<RoofBuild>& roofs, double x, double y)
{
    std::optional<double> low;
    for (const RoofBuild& roof : roofs) {
        for (const RoofFace& face : roof.faces) {
            if (face.part != RoofPart::Underside || face.outline.size() < 3) continue;
            bool inside = false;
            bool onEdge = false;
            for (std::size_t i = 0, j = face.outline.size() - 1; i < face.outline.size(); j = i++) {
                const Vec3& a = face.outline[i];
                const Vec3& b = face.outline[j];
                if (((a.y > y) != (b.y > y)) && (x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)) inside = !inside;
                const SegmentProjection edge = projectOntoSegment({x, y}, {a.x, a.y}, {b.x, b.y});
                onEdge = onEdge || edge.distance < kEdgeTolerance;
            }
            // A point on the edge of a roof is at its edge, not under it: a bay's roof meets the wall face there.
            if (!inside || onEdge) continue;
            const Vec3 n = turning(face.outline);
            if (std::fabs(n.z) < 1e-12) continue;
            const Vec3& o = face.outline.front();
            const double z = o.z - (n.x * (x - o.x) + n.y * (y - o.y)) / n.z;
            low = low ? std::min(*low, z) : z;
        }
    }
    return low;
}

// How far the highest point of the faces that look up stands above the underside of the roofs over it; 0 or less
// when they clear it.
double reachIntoRoofs(const std::vector<RoofFace>& faces, const std::vector<RoofBuild>& roofs)
{
    double worst = -1e9;
    for (const RoofFace& face : faces) {
        if (face.part != RoofPart::Covering && face.part != RoofPart::Parapet) continue;
        for (const Vec3& p : face.outline) {
            if (const std::optional<double> under = undersideAt(roofs, p.x, p.y)) worst = std::max(worst, p.z - *under);
        }
    }
    return worst;
}

// One face turned so that it looks the way wanted points.
PartFace faceToward(std::vector<Vec3> ring, const Vec3& wanted, const std::string& slot)
{
    const Vec3 n = turning(ring);
    if (n.x * wanted.x + n.y * wanted.y + n.z * wanted.z < 0.0) std::reverse(ring.begin(), ring.end());
    PartFace face;
    face.outline = std::move(ring);
    face.slot = slot;
    return face;
}

// The signed area of a ring in world X and Y, positive when it runs anticlockwise.
double worldArea(const std::vector<Vec2>& ring)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % ring.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum / 2.0;
}

// The bay's own frame: x along the wall from the bay's centre, y out from the wall's outside face.
struct Frame {
    Vec2 origin; // plan
    Vec2 along;  // plan, unit
    Vec2 out;    // plan, unit

    // The plan point of a point of the frame.
    Vec2 plan(Vec2 l) const { return {origin.x + along.x * l.x + out.x * l.y, origin.y + along.y * l.x + out.y * l.y}; }
    // The world X and Y of a point of the frame.
    Vec2 world(Vec2 l) const { return planToWorld(plan(l)); }
    // The world point of a point of the frame at a height.
    Vec3 at(Vec2 l, double z) const
    {
        const Vec2 w = world(l);
        return {w.x, w.y, z};
    }
    // The world direction of a direction of the frame.
    Vec3 dir(Vec2 l) const
    {
        const Vec2 p{along.x * l.x + out.x * l.y, along.y * l.x + out.y * l.y};
        return {p.x, -p.y, 0.0};
    }
};

// The open line moved sideways by d (positive to its left, which is out of the bay), with mitred joints and both
// ends slid along their side back onto the wall face.
std::vector<Vec2> offsetLine(const std::vector<Vec2>& line, double d)
{
    const std::size_t n = line.size();
    std::vector<Vec2> out;
    if (n < 2) return out;
    std::vector<Vec2> dirs;
    for (std::size_t j = 0; j + 1 < n; ++j) dirs.push_back(unit2({line[j + 1].x - line[j].x, line[j + 1].y - line[j].y}));
    for (std::size_t i = 0; i < n; ++i) {
        if (i == 0 || i + 1 == n) {
            const Vec2 dir = dirs[i == 0 ? 0 : n - 2];
            Vec2 p = plus(line[i], times(leftOf(dir), d));
            if (std::fabs(dir.y) > 1e-9) p = plus(p, times(dir, -p.y / dir.y));
            out.push_back(p);
            continue;
        }
        const Vec2 a = leftOf(dirs[i - 1]);
        const Vec2 b = leftOf(dirs[i]);
        const Vec2 m = unit2(plus(a, b));
        const double c = std::max(dot2(m, b), 0.2);
        out.push_back(plus(line[i], times(m, d / c)));
    }
    return out;
}

// A prism on a ring of the frame from z0 to z1, its ring turned anticlockwise in the world.
PartPrism prismOf(const Frame& f, const std::vector<Vec2>& local, double z0, double z1, const std::string& slot)
{
    PartPrism prism;
    for (const Vec2& p : local) prism.outline.push_back(f.world(p));
    if (worldArea(prism.outline) < 0.0) std::reverse(prism.outline.begin(), prism.outline.end());
    prism.bottom = z0;
    prism.top = z1;
    prism.slot = slot;
    return prism;
}

// A box along a direction from a point of the frame: s0 to s1 along it, a0 to a1 to its left.
std::vector<Vec2> boxAlong(Vec2 start, Vec2 dir, double s0, double s1, double a0, double a1)
{
    const Vec2 left = leftOf(dir);
    const auto p = [&](double s, double a) { return plus(start, plus(times(dir, s), times(left, a))); };
    return {p(s0, a0), p(s1, a0), p(s1, a1), p(s0, a1)};
}

// Adds a solid between an outer and an inner open line of the same length from z0 to z1: the outside faces in
// outside, the inside faces in inside, the top, bottom and ends in edge.
void addBand(BuildPart& part, const Frame& f, const std::vector<Vec2>& outer, const std::vector<Vec2>& inner, double z0,
             double z1, const std::string& outside, const std::string& inside, const std::string& edge)
{
    if (z1 - z0 <= 1e-6 || outer.size() < 2 || outer.size() != inner.size()) return;
    const std::size_t n = outer.size();
    for (std::size_t j = 0; j + 1 < n; ++j) {
        const Vec2 dir = unit2({outer[j + 1].x - outer[j].x, outer[j + 1].y - outer[j].y});
        part.faces.push_back(faceToward({f.at(outer[j], z0), f.at(outer[j + 1], z0), f.at(outer[j + 1], z1), f.at(outer[j], z1)},
                                        f.dir(leftOf(dir)), outside));
        const Vec2 in = unit2({inner[j + 1].x - inner[j].x, inner[j + 1].y - inner[j].y});
        part.faces.push_back(faceToward({f.at(inner[j], z0), f.at(inner[j + 1], z0), f.at(inner[j + 1], z1), f.at(inner[j], z1)},
                                        f.dir({in.y, -in.x}), inside));
    }
    for (const std::size_t i : {std::size_t{0}, n - 1}) {
        part.faces.push_back(faceToward({f.at(outer[i], z0), f.at(inner[i], z0), f.at(inner[i], z1), f.at(outer[i], z1)},
                                        f.dir({0.0, -1.0}), edge));
    }
    std::vector<Vec2> ring = outer;
    ring.insert(ring.end(), inner.rbegin(), inner.rend());
    std::vector<Vec3> top;
    std::vector<Vec3> bottom;
    for (const Vec2& p : ring) {
        top.push_back(f.at(p, z1));
        bottom.push_back(f.at(p, z0));
    }
    part.faces.push_back(faceToward(std::move(top), {0.0, 0.0, 1.0}, edge));
    part.faces.push_back(faceToward(std::move(bottom), {0.0, 0.0, -1.0}, edge));
}

// Adds a slab over a closed ring of the frame from z0 to z1: its top, its bottom and its sides.
void addSlab(BuildPart& part, const Frame& f, const std::vector<Vec2>& ring, double z0, double z1, const std::string& topSlot,
             const std::string& bottomSlot, const std::string& sideSlot)
{
    if (z1 - z0 <= 1e-6 || ring.size() < 3) return;
    std::vector<Vec3> top;
    std::vector<Vec3> bottom;
    for (const Vec2& p : ring) {
        top.push_back(f.at(p, z1));
        bottom.push_back(f.at(p, z0));
    }
    part.faces.push_back(faceToward(std::move(top), {0.0, 0.0, 1.0}, topSlot));
    part.faces.push_back(faceToward(std::move(bottom), {0.0, 0.0, -1.0}, bottomSlot));
    double area = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % ring.size()];
        area += a.x * b.y - b.x * a.y;
    }
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % ring.size()];
        const Vec2 d = unit2({b.x - a.x, b.y - a.y});
        if (std::hypot(b.x - a.x, b.y - a.y) <= 1e-9) continue;
        const Vec2 outward = area > 0.0 ? Vec2{d.y, -d.x} : leftOf(d);
        part.faces.push_back(faceToward({f.at(a, z0), f.at(b, z0), f.at(b, z1), f.at(a, z1)}, f.dir(outward), sideSlot));
    }
}

// Keeps the part of a ring of points on the side of a vertical plane the normal points to.
std::vector<Vec3> clipRing(const std::vector<Vec3>& ring, const Vec3& origin, const Vec3& normal)
{
    const auto side = [&](const Vec3& p) { return (p.x - origin.x) * normal.x + (p.y - origin.y) * normal.y; };
    std::vector<Vec3> out;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& a = ring[i];
        const Vec3& b = ring[(i + 1) % ring.size()];
        const double sa = side(a);
        const double sb = side(b);
        if (sa >= -1e-9) out.push_back(a);
        if ((sa >= -1e-9) != (sb >= -1e-9)) {
            const double t = sa / (sa - sb);
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t});
        }
    }
    std::vector<Vec3> clean;
    for (const Vec3& p : out) {
        if (!clean.empty() && std::fabs(p.x - clean.back().x) + std::fabs(p.y - clean.back().y) + std::fabs(p.z - clean.back().z) < 1e-9) {
            continue;
        }
        clean.push_back(p);
    }
    while (clean.size() > 1 && std::fabs(clean.front().x - clean.back().x) + std::fabs(clean.front().y - clean.back().y) +
                                       std::fabs(clean.front().z - clean.back().z) < 1e-9) {
        clean.pop_back();
    }
    return clean;
}

// The outline mirrored behind the wall face and closed, so a roof type roofs it as if the bay stood out both ways.
std::vector<Vec2> mirrored(const std::vector<Vec2>& line)
{
    std::vector<Vec2> ring = line;
    for (std::size_t i = line.size() - 1; i-- > 1;) ring.push_back({line[i].x, -line[i].y});
    return ring;
}

// A closed ring of the frame grown outward by d with mitred corners.
std::vector<Vec2> grown(const std::vector<Vec2>& ring, double d)
{
    const std::size_t n = ring.size();
    double area = 0.0;
    for (std::size_t i = 0; i < n; ++i) area += ring[i].x * ring[(i + 1) % n].y - ring[(i + 1) % n].x * ring[i].y;
    const double sign = area > 0.0 ? -1.0 : 1.0;
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 a = unit2({ring[i].x - ring[(i + n - 1) % n].x, ring[i].y - ring[(i + n - 1) % n].y});
        const Vec2 b = unit2({ring[(i + 1) % n].x - ring[i].x, ring[(i + 1) % n].y - ring[i].y});
        const Vec2 na = times(leftOf(a), sign);
        const Vec2 nb = times(leftOf(b), sign);
        const Vec2 m = unit2(plus(na, nb));
        const double c = std::max(dot2(m, nb), 0.2);
        out.push_back(plus(ring[i], times(m, d / c)));
    }
    return out;
}

// The slot a roof face of the bay gets by its part.
std::string roofSlot(RoofPart part, const std::string& covering, const std::string& wall, const std::string& glass)
{
    switch (part) {
    case RoofPart::Covering: return covering;
    case RoofPart::Underside: return partSlot("Soffit", "Soffit", std::nullopt).slot;
    case RoofPart::Edge: return partSlot("Fascia", "Fascia", std::nullopt).slot;
    case RoofPart::Glazing: return glass;
    case RoofPart::Gable:
    case RoofPart::Parapet: return wall;
    }
    return covering;
}

// Makes every bay window of a floor into one part each, through all its storeys.
class BayWindowParts final : public PartMaker {
public:
    std::string_view id() const override { return "bay_windows"; }
    int order() const override { return 18; }
    std::vector<std::string> kinds() const override { return {"bay_window"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            if (!floor.bayWindows.empty()) return true;
        }
        return false;
    }

    // One part for each bay window of the floor whose opening was cut on its own floor.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Plan& plan = input.project->plan;
        const Floor& floor = *input.floor;
        for (const BayWindow& bay : floor.bayWindows) {
            const BayStoreys found = bayWindowStoreys(plan, input.floorIndex, bay);
            if (found.storeys.empty()) {
                out.problems.push_back(problem("bay_window_wall_missing",
                                               "The wall " + bay.wall + " of bay window " + bay.id + " is gone or curved, so the bay is left out.",
                                               floor, bay));
                continue;
            }
            std::vector<BayStorey> storeys;
            for (std::size_t k = 0; k < found.storeys.size(); ++k) {
                const BayStorey& s = found.storeys[k];
                if (s.floorIndex >= plan.floors.size() || !findOpening(plan.floors[s.floorIndex], bayWindowOpeningId(bay, k))) break;
                storeys.push_back(s);
            }
            if (storeys.empty()) {
                out.problems.push_back(problem("bay_window_no_room",
                                               "Bay window " + bay.id + " has no room to open into wall " + bay.wall + ", so it is left out.",
                                               floor, bay));
                continue;
            }
            if (found.cut || storeys.size() < found.storeys.size()) {
                out.problems.push_back(problem("bay_window_cut",
                                               "Bay window " + bay.id + " stops after " + std::to_string(storeys.size()) +
                                                   (storeys.size() == 1 ? " storey" : " storeys") +
                                                   ", because there is no wall in line with room for it above, or its top floor is not above it.",
                                               floor, bay));
            }
            if (!findBayShape(bay.shape)) {
                out.problems.push_back(problem("bay_window_shape_unknown",
                                               "Bay window " + bay.id + " has the shape " + bay.shape + ", which is not known, so the canted shape is built.",
                                               floor, bay));
            }
            if (!findRoofType(bay.roofType)) {
                out.problems.push_back(problem("bay_window_roof_unknown",
                                               "Bay window " + bay.id + " has the roof type " + bay.roofType + ", which is not known, so it gets a flat top.",
                                               floor, bay));
            }
            const std::vector<Vec2> line = bayWindowOutline(bay);
            if (line.size() < 2) continue;
            make(input, floor, bay, storeys, line, out);
        }
        return out;
    }

private:
    // A warning about one bay window.
    static BuildProblem problem(const char* code, std::string message, const Floor& floor, const BayWindow& bay)
    {
        BuildProblem p;
        p.code = code;
        p.severity = BuildSeverity::Warning;
        p.message = std::move(message);
        p.floor = floor.id;
        p.object = bay.id;
        return p;
    }

    // Builds one bay: its part, or the asset put in its place when one is set and fits.
    static void make(const PartInput& input, const Floor& floor, const BayWindow& bay, const std::vector<BayStorey>& storeys,
                     const std::vector<Vec2>& line, PartOutput& out)
    {
        const Project& project = *input.project;
        const std::vector<double>& levels = *input.levels;
        const Wall* wall = findWall(floor, bay.wall);
        if (!wall) return;
        const WallCurve curve = wallCurve(floor, *wall);
        const Vec2 along = tangentAlong(curve, 0.0);
        const Vec2 right = rightOf(along);
        const double sign = storeys[0].side == WallSide::Right ? 1.0 : -1.0;
        const Vec2 centre = pointAlong(curve, bay.offset);
        Frame f;
        f.out = {right.x * sign, right.y * sign};
        f.along = along;
        f.origin = plus(centre, times(f.out, wall->thickness / 2.0));

        const double t = kBayWallThickness;
        const std::vector<Vec2> outer = offsetLine(line, t / 2.0);
        const std::vector<Vec2> inner = offsetLine(line, -t / 2.0);

        // The heights of every storey: the bay floor, the foot and the head of the glass.
        std::vector<double> floorZ;
        std::vector<double> low;
        std::vector<double> high;
        for (std::size_t k = 0; k < storeys.size(); ++k) {
            const double level = levels[storeys[k].floorIndex];
            floorZ.push_back(level + (k == 0 ? bay.base : 0.0));
            low.push_back(floorZ.back() + bay.sill);
            high.push_back(low.back() + bay.height);
        }
        const double bottom = floorZ[0] - kBaySlabThickness;
        const double top = high.back() + kBayHeaderHeight;

        const std::string wallSlot = partSlot(project, Surface::WallOutside, bay.material).slot;
        const std::string insideSlot = partSlot(project, Surface::WallInside, std::nullopt).slot;
        const std::string frameSlot = partSlot(project, Surface::Frame, bay.frameMaterial).slot;
        const std::string glassSlot = partSlot(project, Surface::Glass, std::nullopt).slot;
        const std::string floorSlot = partSlot(project, Surface::Floor, std::nullopt).slot;
        const std::string ceilingSlot = partSlot(project, Surface::Ceiling, std::nullopt).slot;
        const std::string seatSlot = partSlot(project, Surface::Trim, std::nullopt).slot;
        const std::string soffitSlot = partSlot("Soffit", "Soffit", std::nullopt).slot;
        const bool flat = !findRoofType(bay.roofType) || bay.roofType == kFlatRoofId;
        const std::string coveringSlot = partSlot(project, flat ? Surface::FlatRoof : Surface::Roof, bay.roofMaterial).slot;
        const std::string flatCoveringSlot = partSlot(project, Surface::FlatRoof, bay.roofMaterial).slot;
        std::string usedCoveringSlot = coveringSlot;

        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(bay.id) + "_Bay";
        part.kind = "bay_window";
        part.id = bay.id;

        addSlab(part, f, outer, bottom, floorZ[0], floorSlot, soffitSlot, wallSlot);
        for (std::size_t k = 1; k < storeys.size(); ++k) {
            addSlab(part, f, inner, floorZ[k] - kBaySlabThickness, floorZ[k], floorSlot, ceilingSlot, insideSlot);
        }
        addBand(part, f, outer, inner, floorZ[0], low[0], wallSlot, insideSlot, wallSlot);
        for (std::size_t k = 1; k < storeys.size(); ++k) addBand(part, f, outer, inner, high[k - 1], low[k], wallSlot, insideSlot, wallSlot);
        addBand(part, f, outer, inner, high.back(), top, wallSlot, insideSlot, wallSlot);

        // Mullions at every point of the line: posts against the wall at the ends, square bars between panes.
        const std::size_t n = line.size();
        std::vector<Vec2> axis(n);
        std::vector<double> size(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (i == 0 || i + 1 == n) {
                axis[i] = {1.0, 0.0};
                size[i] = kBayPostWidth;
            } else {
                axis[i] = unit2(plus(unit2({line[i].x - line[i - 1].x, line[i].y - line[i - 1].y}),
                                     unit2({line[i + 1].x - line[i].x, line[i + 1].y - line[i].y})));
                size[i] = kBayMullionWidth;
            }
        }
        for (std::size_t k = 0; k < storeys.size(); ++k) {
            for (std::size_t i = 0; i < n; ++i) {
                const double h = size[i] / 2.0;
                part.prisms.push_back(prismOf(f, boxAlong(line[i], axis[i], -h, h, -h, h), low[k], high[k], frameSlot));
            }
            for (std::size_t j = 0; j + 1 < n; ++j) {
                const Vec2 a = line[j];
                const Vec2 b = line[j + 1];
                const double length = std::hypot(b.x - a.x, b.y - a.y);
                const Vec2 dir = unit2({b.x - a.x, b.y - a.y});
                // Where the pane leaves each square: half its size over the larger share of the run along its sides.
                const auto clear = [&](std::size_t i) {
                    const double along = std::fabs(dot2(dir, axis[i]));
                    const double across = std::fabs(dot2(dir, leftOf(axis[i])));
                    return size[i] / 2.0 / std::max({along, across, 1e-6});
                };
                const double s0 = clear(j);
                const double s1 = length - clear(j + 1);
                if (s1 - s0 <= 1e-3) continue;
                const double r = kRailDepth / 2.0;
                const double fw = kOpeningFrameWidth;
                part.prisms.push_back(prismOf(f, boxAlong(a, dir, s0, s1, -r, r), low[k], low[k] + fw, frameSlot));
                part.prisms.push_back(prismOf(f, boxAlong(a, dir, s0, s1, -r, r), high[k] - fw, high[k], frameSlot));
                const double g = kPaneThickness / 2.0;
                if (high[k] - low[k] > 2.0 * fw + 1e-3) {
                    part.prisms.push_back(prismOf(f, boxAlong(a, dir, s0, s1, -g, g), low[k] + fw, high[k] - fw, glassSlot));
                }
            }
            if (bay.sill >= kMinBaySeatSill - 1e-9) {
                part.prisms.push_back(prismOf(f, inner, low[k] - kSeatThickness, low[k], seatSlot));
            }
        }

        // The roof: the type's roof of the outline mirrored behind the wall face, cut at that face.
        double roofTop = top;
        {
            const std::vector<Vec2> section = grown(mirrored(line), t / 2.0);
            const std::vector<Vec2> eaves = grown(mirrored(line), t / 2.0 + kBayRoofOverhang);
            const auto worldPolygon = [&](const std::vector<Vec2>& ring) {
                WorldPolygon p;
                for (const Vec2& q : ring) p.outline.push_back(f.world(q));
                if (worldArea(p.outline) < 0.0) std::reverse(p.outline.begin(), p.outline.end());
                return p;
            };
            RoofInput roof;
            roof.section = worldPolygon(section);
            roof.eaves = {worldPolygon(eaves)};
            roof.base = top;
            roof.settings.type = bay.roofType;
            roof.settings.pitch = bay.roofPitch;
            roof.settings.overhang = kBayRoofOverhang;
            roof.settings.parapet = 0.0;
            const Vec3 way = f.dir({1.0, 0.0});
            roof.direction = {way.x, way.y};
            const RoofType* type = findRoofType(bay.roofType);
            if (type && !type->fits(roof).ok()) type = findRoofType(type->fallback());
            if (!type) type = findRoofType(kFlatRoofId);
            if (type) {
                const Vec3 face = f.at({0.0, 0.0}, 0.0);
                const Vec3 normal = f.dir({0.0, 1.0});
                // The roofs over the bay's top storey, as they are built: the bay's roof must stay under them.
                const std::size_t topFloor = storeys.back().floorIndex;
                const std::vector<RoofBuild> above = floorRoofs(project.plan, topFloor, levels).roofs;
                // Only the roof outside the wall face is built, so only that part can reach into the roofs above.
                const auto outside = [&](const std::vector<RoofFace>& built) {
                    std::vector<RoofFace> kept;
                    for (const RoofFace& rf : built) {
                        RoofFace cut;
                        cut.part = rf.part;
                        cut.outline = clipRing(rf.outline, face, normal);
                        if (cut.outline.size() >= 3) kept.push_back(std::move(cut));
                    }
                    return kept;
                };
                std::vector<RoofFace> roofFaces = type->build(roof);
                const double reach = reachIntoRoofs(outside(roofFaces), above);
                if (reach > kBayRoofClear && type->id() != kFlatRoofId) {
                    const RoofType* flatType = findRoofType(kFlatRoofId);
                    if (flatType) {
                        roof.settings.type = std::string(kFlatRoofId);
                        roof.settings.pitch = 0.0;
                        roofFaces = flatType->build(roof);
                        usedCoveringSlot = flatCoveringSlot;
                        out.problems.push_back(problem("bay_window_roof_flattened",
                                                       "The roof of bay window " + bay.id + " would reach into the roof above it, so it is built flat.",
                                                       floor, bay));
                    }
                }
                if (reachIntoRoofs(outside(roofFaces), above) > kBayRoofClear) {
                    out.problems.push_back(problem("bay_window_roof_in_roof",
                                                   "The roof of bay window " + bay.id + " reaches into the roof above it, even flat. Lower the bay window or its header.",
                                                   floor, bay));
                }
                for (const RoofFace& rf : roofFaces) {
                    std::vector<Vec3> ring = clipRing(rf.outline, face, normal);
                    if (ring.size() < 3) continue;
                    const Vec3 area = turning(ring);
                    if (std::fabs(area.x) + std::fabs(area.y) + std::fabs(area.z) < 1e-9) continue;
                    PartFace pf;
                    pf.outline = std::move(ring);
                    pf.slot = roofSlot(rf.part, usedCoveringSlot, wallSlot, glassSlot);
                    for (const std::vector<Vec3>& hole : rf.holes) {
                        if (clipRing(hole, face, normal).size() == hole.size()) pf.holes.push_back(hole);
                    }
                    for (const Vec3& p : pf.outline) roofTop = std::max(roofTop, p.z);
                    part.faces.push_back(std::move(pf));
                }
            }
        }

        CollisionPiece piece;
        for (const Vec2& p : outer) piece.outline.push_back(f.world(p));
        if (worldArea(piece.outline) < 0.0) std::reverse(piece.outline.begin(), piece.outline.end());
        piece.bottom = bottom;
        piece.top = top;
        part.collision.push_back(std::move(piece));

        // The whole bay as one box for a library asset: width along the wall, depth out from it, front away from it.
        double width = 0.0;
        double depth = 0.0;
        for (const Vec2& p : outer) {
            width = std::max(width, 2.0 * std::fabs(p.x));
            depth = std::max(depth, p.y);
        }
        PartAssetTarget target;
        target.base = f.at({0.0, depth / 2.0}, bottom);
        Vec3 x = f.dir({1.0, 0.0});
        const Vec3 inward = f.dir({0.0, -1.0});
        if (-x.y * inward.x + x.x * inward.y < 0.0) x = {-x.x, -x.y, 0.0};
        target.rotationZ = std::atan2(x.y, x.x);
        target.width = width;
        target.depth = depth;
        target.height = roofTop - bottom;
        PartAssetFitResult fitted = fitPartAsset(input, bay.id, "bay_window", "bay", bay.asset, PartAssetFit::Box, {target});
        for (BuildProblem& p : fitted.problems) {
            if (p.floor.empty()) p.floor = floor.id;
            out.problems.push_back(std::move(p));
        }
        for (PartAssetPlacement& placement : fitted.placements) out.assets.push_back(std::move(placement));
        if (fitted.usePlynthPart) out.parts.push_back(std::move(part));
    }
};

const PartMakerRegistrar registrar(std::make_unique<BayWindowParts>());

}

}
