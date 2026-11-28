#include "plynth/core/BuildParts.h"
#include "plynth/core/SlatScreens.h"
#include "plynth/core/WallGeometry.h"

#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <memory>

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

// Makes the slats of every screen of a floor into one part for each screen.
class SlatScreenParts final : public PartMaker {
public:
    std::string_view id() const override { return "slat_screens"; }
    int order() const override { return 35; }
    std::vector<std::string> kinds() const override { return {"slat_screen"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // One part for each screen of the floor that has a wall and room for at least one slat.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels || input.floorIndex >= input.levels->size()) return out;
        const Floor& floor = *input.floor;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const SlatScreen& screen : floor.slatScreens) {
            const Wall* wall = findWall(floor, screen.wall);
            const WallCurve curve = wall ? wallCurve(floor, *wall) : WallCurve{};
            if (!wall || !curve.valid || !(curve.length > 0.0)) {
                out.problems.push_back(problem("slat_screen_wall_missing",
                                               "The wall " + screen.wall + " of slat screen " + screen.id + " is gone, so it is left out.",
                                               floor, screen));
                continue;
            }
            const SlatLayout layout = layoutSlats(screen, curve.length, wallHeight(floor, *wall));
            if (layout.tooMany) {
                out.problems.push_back(problem("slat_screen_too_many",
                                               "Slat screen " + screen.id + " would need more than " + std::to_string(kMaxSlats) +
                                                   " slats, so it is left out. Use wider slats or a shorter screen.",
                                               floor, screen));
                continue;
            }
            if (layout.cut) {
                out.problems.push_back(problem("slat_screen_outside_wall",
                                               layout.slats.empty()
                                                   ? "Slat screen " + screen.id + " has no room for a slat on wall " + wall->id +
                                                         ", so it is left out."
                                                   : "Slat screen " + screen.id + " reaches past the end or top of wall " + wall->id +
                                                         ", so it is cut to fit.",
                                               floor, screen));
            }
            if (layout.slats.empty()) continue;
            out.parts.push_back(makePart(*input.project, floor, *wall, curve, screen, layout, elevation));
        }
        return out;
    }

private:
    // A warning about one screen.
    static BuildProblem problem(const char* code, std::string message, const Floor& floor, const SlatScreen& screen)
    {
        BuildProblem p;
        p.code = code;
        p.severity = BuildSeverity::Warning;
        p.message = std::move(message);
        p.floor = floor.id;
        p.object = screen.id;
        return p;
    }

    // Where a place u along the wall and w out from its middle line, on the screen's side, lies on the plan.
    static Vec2 facePoint(const WallCurve& curve, double side, double u, double w)
    {
        const double at = std::clamp(u, 0.0, curve.length);
        const Vec2 base = pointAlong(curve, at);
        const Vec2 out = rightOf(tangentAlong(curve, at));
        return {base.x + out.x * side * w, base.y + out.y * side * w};
    }

    // The footprint of the screen's depth between two places along the wall, cut into pieces that follow a
    // curved wall, each a convex ring in world X and Y running anticlockwise.
    static std::vector<std::vector<Vec2>> footprints(const WallCurve& curve, double side, double back, double front, double from,
                                                     double to)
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

    // The part of one screen: a box for each slat and a collision box over the whole screen.
    static BuildPart makePart(const Project& project, const Floor& floor, const Wall& wall, const WallCurve& curve,
                              const SlatScreen& screen, const SlatLayout& layout, double elevation)
    {
        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(screen.id) + "_SlatScreen";
        part.kind = "slat_screen";
        part.id = screen.id;
        part.bevel = false;
        part.uv = PartUv::Grain;
        const std::string slot = partSlot(project, Surface::Deck, screen.material).slot;
        const double side = screen.side == WallSide::Right ? 1.0 : -1.0;
        const double back = wall.thickness / 2.0 + screen.offset;
        const double front = back + screen.slatDepth;
        const bool vertical = screen.direction != "horizontal";
        const double bottom = elevation + layout.bottom;
        const double top = elevation + layout.top;
        for (const SlatLayout::Slat& slat : layout.slats) {
            if (vertical) {
                for (std::vector<Vec2>& ring : footprints(curve, side, back, front, slat.low, slat.high)) {
                    part.prisms.push_back({std::move(ring), {}, bottom, top, slot, std::string()});
                }
            } else {
                for (std::vector<Vec2>& ring : footprints(curve, side, back, front, layout.from, layout.to)) {
                    part.prisms.push_back({std::move(ring), {}, elevation + slat.low, elevation + slat.high, slot, std::string()});
                }
            }
        }
        const double first = layout.slats.front().low;
        const double last = layout.slats.back().high;
        const double lowest = vertical ? bottom : elevation + first;
        const double highest = vertical ? top : elevation + last;
        const double from = vertical ? first : layout.from;
        const double to = vertical ? last : layout.to;
        for (std::vector<Vec2>& ring : footprints(curve, side, back, front, from, to)) {
            part.collision.push_back({std::move(ring), lowest, highest});
        }
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<SlatScreenParts>());

}

}
