#include "plynth/core/BuildParts.h"
#include "plynth/core/FalseCeilings.h"
#include "plynth/core/Items.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/SplitLevels.h"

#include "ceilings/CeilingShapes.h"
#include "parts/PartAssetBoxes.h"
#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

using Paths = Clipper2Lib::PathsD;

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    std::replace(out.begin(), out.end(), '-', '_');
    return out;
}

// A warning about a room's false ceiling.
BuildProblem ceilingProblem(const PartInput& input, std::string code, std::string message, const Id& room)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = BuildSeverity::Warning;
    p.message = std::move(message);
    p.floor = input.floor->id;
    p.object = room;
    p.step = std::string(kCheckStep);
    return p;
}

// Adds the pieces of an area less the cutouts as boards raised from bottom to top.
void addBoards(BuildPart& part, const Paths& area, const Paths& cuts, double bottom, double top, const std::string& slot)
{
    if (area.empty() || !(top > bottom)) return;
    const Paths kept = cuts.empty() ? area : clipped(Clipper2Lib::ClipType::Difference, area, cuts);
    for (WorldPolygon& polygon : partgeometry::polygonsOf(kept)) {
        PartPrism prism;
        prism.outline = std::move(polygon.outline);
        prism.holes = std::move(polygon.holes);
        prism.bottom = bottom;
        prism.top = top;
        prism.slot = slot;
        part.prisms.push_back(std::move(prism));
    }
}

// The ribs of a coffered middle: bars kRibWidth wide that split the middle's box into near square coffers about
// cofferSize across, kept inside the middle.
Paths ribsOf(const Paths& middle, double cofferSize)
{
    if (middle.empty()) return {};
    struct {
        double left = 1e300, top = 1e300, right = -1e300, bottom = -1e300;
    } box;
    for (const Clipper2Lib::PathD& path : middle) {
        for (const Clipper2Lib::PointD& p : path) {
            box.left = std::min(box.left, p.x);
            box.right = std::max(box.right, p.x);
            box.top = std::min(box.top, p.y);
            box.bottom = std::max(box.bottom, p.y);
        }
    }
    const double w = box.right - box.left;
    const double h = box.bottom - box.top;
    const int across = std::max(1, static_cast<int>(std::lround(w / cofferSize)));
    const int down = std::max(1, static_cast<int>(std::lround(h / cofferSize)));
    const double half = ceilings::kRibWidth / 2.0;
    const auto bar = [](double x0, double y0, double x1, double y1) {
        Clipper2Lib::PathD path;
        path.emplace_back(x0, y0);
        path.emplace_back(x1, y0);
        path.emplace_back(x1, y1);
        path.emplace_back(x0, y1);
        return path;
    };
    Paths bars;
    for (int i = 1; i < across; ++i) {
        const double x = box.left + i * w / across;
        bars.push_back(bar(x - half, box.top, x + half, box.bottom));
    }
    for (int j = 1; j < down; ++j) {
        const double y = box.top + j * h / down;
        bars.push_back(bar(box.left, y - half, box.right, y + half));
    }
    if (bars.empty()) return {};
    const Paths joined = Clipper2Lib::Union(bars, Clipper2Lib::FillRule::NonZero, kRingDigits);
    return clipped(Clipper2Lib::ClipType::Intersection, joined, middle);
}

// The hidden light of a cove: a strip along every edge of the band's inner outline, just behind the lip, shining
// in toward the raised middle and up at it.
void addCoveLights(const Paths& middle, const Id& room, double z, PartOutput& out)
{
    for (const Clipper2Lib::PathD& path : ceilings::offsetPaths(middle, ceilings::kCoveLightInset)) {
        const std::vector<Vec2> ring = ringOfPath(path);
        if (ring.size() < 3 || ringAreaOf(ring) <= 0.0) continue;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2 a = ring[i];
            const Vec2 b = ring[(i + 1) % ring.size()];
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            if (length < 1e-3) continue;
            const Vec2 in{-(b.y - a.y) / length, (b.x - a.x) / length};
            StripLight light;
            light.id = room;
            light.start = {a.x, a.y, z};
            light.end = {b.x, b.y, z};
            light.facing = {in.x / std::sqrt(2.0), in.y / std::sqrt(2.0), 1.0 / std::sqrt(2.0)};
            light.width = ceilings::kCoveLightWidth;
            light.power = blenderWatts(stripLumensPerMetre(LightStripKind::Cove, ceilings::kCovePowerPerMetre) * length);
            out.lights.push_back(light);
        }
    }
}

// Says whether one ring of world points is a rectangle.
bool isRectangle(const std::vector<Vec2>& ring)
{
    if (ring.size() != 4) return false;
    for (std::size_t i = 0; i < 4; ++i) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[(i + 1) % 4];
        const Vec2& c = ring[(i + 2) % 4];
        const Vec2 u{b.x - a.x, b.y - a.y};
        const Vec2 v{c.x - b.x, c.y - b.y};
        const double lu = std::hypot(u.x, u.y);
        const double lv = std::hypot(v.x, v.y);
        if (!(lu > 1e-6) || !(lv > 1e-6)) return false;
        if (std::fabs(u.x * v.x + u.y * v.y) / (lu * lv) > 1e-3) return false;
    }
    return true;
}

// Tries the false ceiling's asset over the room's rectangle from the underside up to the ceiling. Says whether
// Plynth's false ceiling is still to be built.
bool ceilingAsset(const PartInput& input, const Room& room, const Paths& area, double low, double high, PartOutput& out)
{
    const FalseCeiling& ceiling = *room.falseCeiling;
    std::vector<Vec2> ring;
    if (area.size() == 1) ring = partgeometry::withoutRepeatedPoints(ringOfPath(area.front()));
    if (!isRectangle(ring)) {
        out.problems.push_back(partassets::cannotFitShape(input, room.id, "false_ceiling", ceiling.asset->id,
                                                          "the room is not a rectangle."));
        return true;
    }
    std::vector<Vec3> corners;
    for (const Vec2& p : ring) {
        corners.push_back({p.x, p.y, low});
        corners.push_back({p.x, p.y, high});
    }
    const Vec2 along{ring[1].x - ring[0].x, ring[1].y - ring[0].y};
    const PartAssetTarget box = partassets::boxAround(corners, {along.y, -along.x});
    return partassets::takeFit(
        fitPartAsset(input, room.id, "false_ceiling", "false_ceiling", ceiling.asset, PartAssetFit::Box, {box}), out);
}

// Builds Plynth's false ceiling of a room: boards, a band and raised middle, a cove lip and light, or ribs, as its
// style's flags say, with holes where fixtures cut it.
void buildCeiling(const PartInput& input, const Room& room, const Paths& area, double low, PartOutput& out)
{
    const Floor& floor = *input.floor;
    const FalseCeiling& ceiling = *room.falseCeiling;
    const double t = ceilings::kBoardThickness;
    const std::string slot =
        partSlot(*input.project, Surface::Ceiling, ceiling.material ? ceiling.material : room.ceilingMaterial).slot;
    const Paths cuts = ceilings::fixtureCutouts(floor, room);

    BuildPart part;
    part.object = plain(floor.id) + "_" + plain(room.id) + "_FalseCeiling";
    part.kind = "false_ceiling";
    part.id = room.id;
    part.bevel = false;
    part.uv = PartUv::World;

    const ceilings::CeilingForm form = ceilings::formOf(ceiling);
    const Paths middle = form.band ? ceilings::middlePaths(area, ceiling) : Paths{};
    if (!form.band || middle.empty()) {
        addBoards(part, area, cuts, low, low + t, slot);
    } else if (form.cove) {
        const Paths band = clipped(Clipper2Lib::ClipType::Difference, area, middle);
        addBoards(part, band, cuts, low, low + t, slot);
        const Paths lipOuter = ceilings::offsetPaths(middle, ceilings::kCoveLipWidth);
        const Paths lip = clipped(Clipper2Lib::ClipType::Intersection,
                                  clipped(Clipper2Lib::ClipType::Difference, lipOuter, middle), area);
        addBoards(part, lip, cuts, low + t, low + t + ceilings::kCoveLipHeight, slot);
        const Paths over = clipped(Clipper2Lib::ClipType::Intersection, ceilings::offsetPaths(middle, ceilings::kCoveReach), area);
        addBoards(part, over, cuts, low + ceiling.step, low + ceiling.step + t, slot);
        if (ceiling.coveLight) addCoveLights(middle, room.id, low + t + 0.01, out);
    } else {
        const Paths band = clipped(Clipper2Lib::ClipType::Difference, area, middle);
        addBoards(part, band, cuts, low, low + ceiling.step + t, slot);
        addBoards(part, middle, cuts, low + ceiling.step, low + ceiling.step + t, slot);
        if (form.coffers && ceiling.step > 1e-6) addBoards(part, ribsOf(middle, ceiling.cofferSize), cuts, low, low + ceiling.step, slot);
    }
    if (!part.prisms.empty()) out.parts.push_back(std::move(part));
}

// Makes the false ceilings of every room that has one, or places their asset when it fits.
class FalseCeilingMaker final : public PartMaker {
public:
    std::string_view id() const override { return "false_ceilings"; }
    int order() const override { return 45; }
    std::vector<std::string> kinds() const override { return {"false_ceiling"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // Listed only when a room has a false ceiling, so other plans keep their export job.
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Room& room : floor.rooms) {
                if (room.falseCeiling) return true;
            }
        }
        return false;
    }

    // The false ceilings of one floor's rooms, in room order.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double level = (*input.levels)[input.floorIndex];
        for (const Room& room : floor.rooms) {
            if (!room.falseCeiling) continue;
            Paths area = ceilings::roomAreaPaths(floor, room);
            const bool closed = !area.empty();
            if (closed && input.floors && input.floorIndex < input.floors->size()) {
                // Stair wells and floor voids above the room are open to the sky: the board stops at their edge.
                for (const RoomBuild& built : (*input.floors)[input.floorIndex].rooms) {
                    if (built.id != room.id) continue;
                    area = clipped(Clipper2Lib::ClipType::Intersection, area, partgeometry::pathsOf(built.ceilingPolygons));
                    break;
                }
                if (area.empty()) continue;
            }
            if (!closed) {
                out.problems.push_back(ceilingProblem(input, "false_ceiling_room_open",
                                                      "The false ceiling of room " + room.id +
                                                          " is left out, since the room's walls do not close.",
                                                      room.id));
                continue;
            }
            if (!findFalseCeilingStyle(room.falseCeiling->style)) {
                out.problems.push_back(ceilingProblem(input, "false_ceiling_style_unknown",
                                                      "The false ceiling of room " + room.id + " has the style " +
                                                          room.falseCeiling->style + ", which Plynth does not know, so it is built flat.",
                                                      room.id));
            }
            const double low = level + roomCeilingUnderside(floor, room);
            if (room.falseCeiling->asset && !ceilingAsset(input, room, area, low, level + roomLevel(floor, room).ceiling, out)) continue;
            buildCeiling(input, room, area, low, out);
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<FalseCeilingMaker>());

}

}
