#include "plynth/core/BuildParts.h"
#include "plynth/core/Materials.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/Rafters.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/commands/RoofEaveCommands.h"

#include "parts/PartAssetBoxes.h"
#include "parts/PartGeometry.h"
#include "roofs/RoofParts.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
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

Vec3 minus(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 plus(const Vec3& a, const Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 times(const Vec3& a, double s)
{
    return {a.x * s, a.y * s, a.z * s};
}

double dot3(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The area vector of a ring of points (Newell), pointing the way the ring looks.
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

// How one rafter lies: its top edge from foot to tip, the way across it and the way up from its top face.
struct RafterFrame {
    Vec3 foot;
    Vec3 tip;
    Vec2 out;          // unit, the way it runs out seen from above
    Vec3 across;       // unit, level, to its left seen from above
    Vec3 up;           // unit, square to it and to across, upward
    double length = 0.0;
    double tilt = 0.0; // radians it falls toward the tip
};

// The frame of a rafter. Empty for one that runs straight up or has no length.
std::optional<RafterFrame> frameOf(const RafterPlace& place)
{
    const Vec3 run = minus(place.tip, place.foot);
    const double level = std::hypot(run.x, run.y);
    const double length = std::sqrt(dot3(run, run));
    if (!(level > 1e-9) || !(length > 1e-9)) return std::nullopt;
    RafterFrame f;
    f.foot = place.foot;
    f.tip = place.tip;
    f.out = {run.x / level, run.y / level};
    f.across = {-f.out.y, f.out.x, 0.0};
    const Vec3 d = times(run, 1.0 / length);
    Vec3 up{-d.z * d.x, -d.z * d.y, 1.0 - d.z * d.z};
    const double size = std::sqrt(dot3(up, up));
    f.up = times(up, 1.0 / size);
    f.length = length;
    f.tilt = std::atan2(place.foot.z - place.tip.z, level);
    return f;
}

// The six faces of one rafter, hanging depth below its top edge.
void addRafterFaces(BuildPart& part, const RafterFrame& f, double width, double depth, const std::string& slot)
{
    const Vec3 side = times(f.across, width / 2.0);
    const Vec3 down = times(f.up, -depth);
    const Vec3 a = minus(f.foot, side);
    const Vec3 b = plus(f.foot, side);
    const Vec3 c = plus(f.tip, side);
    const Vec3 d = minus(f.tip, side);
    const Vec3 ab = plus(a, down);
    const Vec3 bb = plus(b, down);
    const Vec3 cb = plus(c, down);
    const Vec3 db = plus(d, down);
    const Vec3 along = minus(f.tip, f.foot);
    part.faces.push_back(faceToward({a, b, c, d}, f.up, slot));
    part.faces.push_back(faceToward({ab, bb, cb, db}, times(f.up, -1.0), slot));
    part.faces.push_back(faceToward({b, c, cb, bb}, f.across, slot));
    part.faces.push_back(faceToward({a, d, db, ab}, times(f.across, -1.0), slot));
    part.faces.push_back(faceToward({a, b, bb, ab}, times(along, -1.0), slot));
    part.faces.push_back(faceToward({d, c, cb, db}, along, slot));
}

// The box an asset fills for one rafter: its bottom centre, turned so its own -y runs out along the rafter, tilted
// by rotationX about its own x so it falls with the rafter.
PartAssetTarget targetOf(const RafterFrame& f, double width, double depth)
{
    PartAssetTarget t;
    t.base = plus(times(plus(f.foot, f.tip), 0.5), times(f.up, -depth));
    t.rotationZ = std::atan2(f.out.x, -f.out.y);
    t.rotationX = f.tilt;
    t.width = width;
    t.depth = f.length;
    t.height = depth;
    return t;
}

// The direction a roof type gets: the setting, or along the longer side of the section's bounding box. As Roofs.cpp.
Vec2 directionOf(const RoofSettings& settings, const WorldPolygon& section)
{
    if (settings.direction) {
        const double r = *settings.direction * std::numbers::pi / 180.0;
        return {std::cos(r), -std::sin(r)};
    }
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const Vec2& p : section.outline) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    return (x1 - x0) >= (y1 - y0) ? Vec2{1.0, 0.0} : Vec2{0.0, -1.0};
}

// What the roof type of a section was given, worked out again as floorRoofs works it out.
RoofInput inputOf(const RoofArea& area, const RoofType& type, double base, const std::vector<WorldPolygon>& above)
{
    RoofInput input;
    input.section = pg::worldPolygonOf(area.area);
    input.settings = area.settings;
    input.base = base;
    input.direction = directionOf(area.settings, input.section);
    input.above = above;
    std::vector<WorldPolygon> eaves{input.section};
    bool moved = false;
    if (type.usesOverhang() && area.settings.overhang > 1e-9) {
        eaves = roofparts::inset(eaves, -area.settings.overhang);
        moved = true;
    }
    if (!above.empty()) {
        eaves = roofparts::without(eaves, above);
        moved = true;
    }
    input.eaves = moved ? roofparts::tidied(eaves) : eaves;
    return input;
}

// The stretches of the line through o along n that lie inside the polygon, as distances from o, in order.
std::vector<std::pair<double, double>> insideAlong(const WorldPolygon& polygon, Vec2 o, Vec2 n)
{
    std::vector<double> ts;
    std::vector<const std::vector<Vec2>*> rings{&polygon.outline};
    for (const std::vector<Vec2>& hole : polygon.holes) rings.push_back(&hole);
    for (const std::vector<Vec2>* ring : rings) {
        const std::size_t count = ring->size();
        for (std::size_t i = 0; i < count; ++i) {
            const Vec2& p = (*ring)[i];
            const Vec2& q = (*ring)[(i + 1) % count];
            const double dp = n.x * (p.y - o.y) - n.y * (p.x - o.x);
            const double dq = n.x * (q.y - o.y) - n.y * (q.x - o.x);
            if ((dp > 0.0) == (dq > 0.0)) continue;
            const double s = dp / (dp - dq);
            const Vec2 m{p.x + (q.x - p.x) * s, p.y + (q.y - p.y) * s};
            ts.push_back((m.x - o.x) * n.x + (m.y - o.y) * n.y);
        }
    }
    std::sort(ts.begin(), ts.end());
    std::vector<std::pair<double, double>> out;
    for (std::size_t i = 0; i + 1 < ts.size(); i += 2) out.emplace_back(ts[i], ts[i + 1]);
    return out;
}

// The storeys a canopy at bottom to top meets on its own floor and every floor above it, seen from above.
std::vector<WorldPolygon> blockingStoreys(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels,
                                          double bottom, double top)
{
    std::vector<WorldPolygon> out;
    for (std::size_t j = floorIndex; j < plan.floors.size() && j < levels.size(); ++j) {
        const double low = j == floorIndex ? levels[j] : levels[j] - plan.floors[j - 1].slabThickness;
        const double high = levels[j] + floorRise(plan.floors[j]);
        if (!(bottom < high - 1e-6 && low < top - 1e-6)) continue;
        for (WorldPolygon& p : pg::worldPolygonsOf(floorFootprint(plan.floors[j]))) out.push_back(std::move(p));
    }
    return out;
}

// The rafters under a canopy: square to its longest edge against the building (or its longest edge when it stands
// free), spacing apart, from that edge across to the far side and tail beyond it, their tops on the canopy's
// underside.
std::vector<RafterPlace> canopyLayout(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels,
                                      const Canopy& canopy, const ExposedRafters& rafters)
{
    std::vector<RafterPlace> out;
    const std::vector<Vec2> planOutline = pg::withoutRepeatedPoints(pg::pointsOf(canopy.outline));
    if (planOutline.size() < 3 || floorIndex >= levels.size()) return out;
    WorldPolygon outline;
    outline.outline = pg::anticlockwise(pg::worldRingOf(planOutline));
    const double bottom = levels[floorIndex] + canopy.height;
    const std::vector<WorldPolygon> blocked =
        blockingStoreys(plan, floorIndex, levels, bottom, bottom + canopy.thickness);
    const std::vector<WorldPolygon> region =
        blocked.empty() ? std::vector<WorldPolygon>{outline} : roofparts::tidied(roofparts::without({outline}, blocked));
    const double half = rafters.width / 2.0;

    for (const WorldPolygon& piece : region) {
        const std::vector<Vec2>& ring = piece.outline;
        const std::size_t n = ring.size();
        if (n < 3) continue;
        std::size_t best = n;
        double bestLength = 0.0;
        bool bestAgainst = false;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2& a = ring[i];
            const Vec2& b = ring[(i + 1) % n];
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            const bool against = !blocked.empty() && roofparts::freeParts(a, b, blocked).empty();
            if ((against && !bestAgainst) || (against == bestAgainst && length > bestLength)) {
                best = i;
                bestLength = length;
                bestAgainst = against;
            }
        }
        if (best == n || !(bestLength > 1e-6)) continue;
        const Vec2 a = ring[best];
        const Vec2 b = ring[(best + 1) % n];
        const Vec2 along{(b.x - a.x) / bestLength, (b.y - a.y) / bestLength};
        const Vec2 in{-along.y, along.x};
        double s0 = 1e300;
        double s1 = -1e300;
        for (const Vec2& p : ring) {
            const double s = (p.x - a.x) * along.x + (p.y - a.y) * along.y;
            s0 = std::min(s0, s);
            s1 = std::max(s1, s);
        }
        const double span = s1 - s0;
        if (span < rafters.width) continue;
        const int count = static_cast<int>(std::floor((span - rafters.width) / rafters.spacing + 1e-9)) + 1;
        const double first = s0 + (span - (count - 1) * rafters.spacing) / 2.0;
        for (int k = 0; k < count; ++k) {
            const double s = first + k * rafters.spacing;
            const Vec2 o{a.x + along.x * s, a.y + along.y * s};
            const auto stretch = [&](double u) -> std::optional<std::pair<double, double>> {
                const Vec2 from{o.x + along.x * u, o.y + along.y * u};
                for (const auto& [t0, t1] : insideAlong(piece, from, in)) {
                    if (t1 > 1e-6) return std::make_pair(std::max(t0, 0.0), t1);
                }
                return std::nullopt;
            };
            const std::optional<std::pair<double, double>> mid = stretch(0.0);
            const std::optional<std::pair<double, double>> left = stretch(-half);
            const std::optional<std::pair<double, double>> right = stretch(half);
            if (!mid || !left || !right) continue;
            const double start = std::max({mid->first, left->first, right->first});
            const double end = std::min({mid->second, left->second, right->second});
            if (end - start < rafters.width) continue;
            const Vec2 foot{o.x + in.x * start, o.y + in.y * start};
            const Vec2 tip{o.x + in.x * (end + rafters.tail), o.y + in.y * (end + rafters.tail)};
            out.push_back({{foot.x, foot.y, bottom}, {tip.x, tip.y, bottom}});
        }
    }
    return out;
}

// The rafters of one roof (the default, a section or a canopy) on one floor. The values are a copy, since the roof
// areas they come from are gone by the time the parts are made.
struct RoofRafters {
    Id id;
    ExposedRafters rafters;
    std::vector<RafterPlace> places;
};

// Builds the exposed rafters of a floor (Rafters.h): one part for each roof that has them, or the asset copies
// that replace them.
class ExposedRafterParts final : public PartMaker {
public:
    std::string_view id() const override { return "exposed_rafters"; }
    int order() const override { return 52; }
    std::vector<std::string> kinds() const override { return {"rafter"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // Listed only when some roof or canopy has rafters.
    bool listedFor(const Project& project) const override
    {
        const Plan& plan = project.plan;
        if (plan.roof.rafters) return true;
        for (const RoofSection& section : plan.roofSections) {
            if (section.settings.rafters) return true;
        }
        for (const Floor& floor : plan.floors) {
            for (const Canopy& canopy : floor.canopies) {
                if (canopy.roof.rafters) return true;
            }
        }
        return false;
    }

    // The rafters of every roof section of the floor that has them, then of its canopies.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.project || !input.floor || !input.levels || input.floorIndex >= input.levels->size()) return out;
        if (!listedFor(*input.project)) return out;
        const Project& project = *input.project;
        const Plan& plan = project.plan;
        const Floor& floor = *input.floor;
        const std::vector<double>& levels = *input.levels;
        std::vector<RoofRafters> roofs;
        const auto entry = [&roofs](const Id& roofId, const ExposedRafters& values) -> RoofRafters& {
            for (RoofRafters& r : roofs) {
                if (r.id == roofId) return r;
            }
            roofs.push_back({roofId, values, {}});
            return roofs.back();
        };

        const FloorBuild* build = input.floors && !input.floors->empty() ? &input.floors->back() : nullptr;
        if (build && build->id != floor.id) build = nullptr;
        if (build) {
            const double base = levels[input.floorIndex] + floorRise(floor);
            std::vector<WorldPolygon> above;
            if (input.floorIndex + 1 < plan.floors.size()) {
                above = pg::worldPolygonsOf(floorFootprint(plan.floors[input.floorIndex + 1]));
            }
            for (const RoofArea& area : roofAreasOf(plan, floor.id)) {
                if (!area.settings.rafters) continue;
                const auto roof = std::find_if(build->roofs.begin(), build->roofs.end(),
                                               [&area](const RoofBuild& r) { return r.index == area.index; });
                if (roof == build->roofs.end() || roof->faces.empty()) continue;
                const RoofType* type = findRoofType(roof->type);
                if (!type) continue;
                const RoofInput roofInput = inputOf(area, *type, base, above);
                const Id roofId = area.section.empty() ? Id(kRoofDefaultPartId) : area.section;
                RoofRafters& r = entry(roofId, *area.settings.rafters);
                for (const RafterPlace& place : rafterLayout(roofInput, roof->faces, *area.settings.rafters)) {
                    r.places.push_back(place);
                }
            }
        }
        for (const Canopy& canopy : floor.canopies) {
            if (!canopy.roof.rafters) continue;
            RoofRafters& r = entry(canopy.id, *canopy.roof.rafters);
            r.places = canopyLayout(plan, input.floorIndex, levels, canopy, *canopy.roof.rafters);
        }

        for (const RoofRafters& r : roofs) {
            if (r.places.empty()) continue;
            const ExposedRafters& rafters = r.rafters;
            std::vector<RafterFrame> frames;
            for (const RafterPlace& place : r.places) {
                if (std::optional<RafterFrame> f = frameOf(place)) frames.push_back(*f);
            }
            if (frames.empty()) continue;
            if (rafters.asset) {
                std::vector<PartAssetTarget> targets;
                for (const RafterFrame& f : frames) targets.push_back(targetOf(f, rafters.width, rafters.depth));
                const PartAssetFitResult fitted =
                    fitPartAsset(input, r.id, "rafter", "rafter", rafters.asset, PartAssetFit::Box, targets);
                if (!partassets::takeFit(fitted, out)) continue;
            }
            BuildPart part;
            part.object = plain(floor.id) + "_" + plain(r.id) + "_Rafters";
            part.kind = "rafter";
            part.id = r.id;
            part.bevel = false;
            part.uv = PartUv::Grain;
            std::optional<std::string> material = rafters.material;
            if (!material) material = surfaceDefaultMaterial(project, Surface::Deck).material;
            const std::string slot = partSlot("Rafter", "Deck", material).slot;
            for (const RafterFrame& f : frames) addRafterFaces(part, f, rafters.width, rafters.depth, slot);
            out.parts.push_back(std::move(part));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<ExposedRafterParts>());

}

}
