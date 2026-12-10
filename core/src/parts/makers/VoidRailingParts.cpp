#include "plynth/core/BuildParts.h"
#include "plynth/core/DoubleHeight.h"
#include "plynth/core/FloorVoids.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/Railings.h"

#include "FloorVoidSupport.h"
#include "parts/PartAssetBoxes.h"
#include "parts/PartRings.h"
#include "railings/RailingPlace.h"
#include "railings/RailingSupport.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

namespace {

constexpr double kVoidRailingInset = 0.05; // metres from the void's edge out to the rail's line, on the floor
constexpr double kVoidPostSize = 0.08;     // metres, the plan side of the box a post asset fills
constexpr double kVoidPanelDepth = 0.05;   // metres, the depth of the box a panel asset fills (its own is kept)

// The void's outline turned left on the plan, so the floor round it lies to the right of each edge.
std::vector<PlanXY> leftOutline(const FloorVoid& floorVoid)
{
    std::vector<PlanXY> out = floorVoid.outline;
    if (signedArea(parts::pointsOf(out)) < 0.0) std::reverse(out.begin(), out.end());
    return out;
}

// A line pushed to its right by the inset, mitred at its corners. A line that ends where it starts is a loop.
std::vector<PlanXY> pushedRight(const std::vector<PlanXY>& line)
{
    const std::size_t n = line.size();
    if (n < 2) return line;
    const bool loop = n >= 4 && std::hypot(line.front().x - line.back().x, line.front().y - line.back().y) < 1e-9;
    // The unit normal to the right of the edge from point a to point b.
    const auto rightOf = [&](std::size_t a, std::size_t b) {
        const double dx = line[b].x - line[a].x;
        const double dy = line[b].y - line[a].y;
        const double length = std::hypot(dx, dy);
        return length < 1e-12 ? Vec2{0.0, 0.0} : Vec2{dy / length, -dx / length};
    };
    std::vector<PlanXY> out;
    for (std::size_t i = 0; i < n; ++i) {
        std::optional<Vec2> before;
        std::optional<Vec2> after;
        if (i > 0) before = rightOf(i - 1, i);
        else if (loop) before = rightOf(n - 2, n - 1);
        if (i + 1 < n) after = rightOf(i, i + 1);
        else if (loop) after = rightOf(0, 1);
        Vec2 shift{0.0, 0.0};
        if (before && after) {
            const double join = std::max(0.25, 1.0 + before->x * after->x + before->y * after->y);
            shift = {(before->x + after->x) / join, (before->y + after->y) / join};
        } else {
            shift = before ? *before : *after;
        }
        out.push_back({line[i].x + shift.x * kVoidRailingInset, line[i].y + shift.y * kVoidRailingInset});
    }
    return out;
}

// The rail's runs on one floor: along the free edges of the void's outline, never along a wall of that floor, each
// pushed out onto the floor so the rail does not stand over the hole.
std::vector<std::vector<RailingRun>> railLines(const Plan& plan, const Floor& floor, const FloorVoid& floorVoid,
                                               const std::vector<double>& levels)
{
    std::vector<std::vector<RailingRun>> out;
    Deck probe;
    probe.outline = leftOutline(floorVoid);
    for (const std::vector<PlanXY>& line : openDeckEdges(floor, probe)) {
        Railing rail;
        rail.points = pushedRight(line);
        rail.height = floorVoid.railingHeight;
        std::vector<RailingRun> runs = railingRuns(plan, floor, rail, levels);
        if (!runs.empty()) out.push_back(std::move(runs));
    }
    return out;
}

// The boxes the post and panel assets of a rail fill: one at every post place, one in each gap between posts.
struct RailBoxes {
    std::vector<PartAssetTarget> posts;
    std::vector<PartAssetTarget> panels;
};

RailBoxes railBoxes(const std::vector<std::vector<RailingRun>>& lines, double height)
{
    RailBoxes out;
    for (const std::vector<RailingRun>& runs : lines) {
        for (std::size_t i = 0; i < runs.size(); ++i) {
            const RailingRun& run = runs[i];
            const double dx = run.end.x - run.start.x;
            const double dy = run.end.y - run.start.y;
            const double length = std::hypot(dx, dy);
            if (length < 1e-9) continue;
            const Vec2 along{dx / length, dy / length};
            const double turn = std::atan2(along.y, along.x);
            const auto at = [&](double u) { return Vec3{run.start.x + along.x * u, run.start.y + along.y * u, run.start.z}; };
            const RailingRunInput input = railing::runInputOf(runs, i, height);
            for (const double u : railing::postPositions(input)) {
                PartAssetTarget box;
                box.base = at(u);
                box.rotationZ = turn;
                box.width = kVoidPostSize;
                box.depth = kVoidPostSize;
                box.height = height;
                out.posts.push_back(box);
            }
            const std::vector<double> ends = railing::bayEnds(input);
            for (std::size_t k = 0; k + 1 < ends.size(); ++k) {
                const double gap = ends[k + 1] - ends[k];
                if (gap < 1e-6) continue;
                PartAssetTarget box;
                box.base = at((ends[k] + ends[k + 1]) / 2.0);
                box.rotationZ = turn;
                box.width = gap;
                box.depth = kVoidPanelDepth;
                box.height = height;
                out.panels.push_back(box);
            }
        }
    }
    return out;
}

// Makes the guard rail of every void that opens a floor, along its free edges, in its railing style or with its post
// and panel assets.
class VoidRailingParts final : public PartMaker {
public:
    std::string_view id() const override { return "void_railings"; }
    int order() const override { return 31; }
    std::vector<std::string> kinds() const override { return {"void_railing"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // Listed only for a plan with a void or a double height room that has a rail, so other plans keep the export job they had.
    bool listedFor(const Project& project) const override
    {
        for (const Floor& floor : project.plan.floors) {
            for (const FloorVoid& v : floor.voids) {
                if (v.railing) return true;
            }
        }
        for (const DoubleHeightRoom& d : doubleHeightRooms(project.plan)) {
            if (d.opening.railing) return true;
        }
        return false;
    }

    // The rails of every void that opens this floor, and the problems of the voids drawn on it.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Plan& plan = input.project->plan;
        const Floor& floor = *input.floor;
        for (BuildProblem& problem : floorvoid::voidProblems(plan, floor)) out.problems.push_back(std::move(problem));
        if (!input.levels) return out;
        for (std::size_t i = 0; i < plan.floors.size(); ++i) {
            for (const FloorVoid& v : plan.floors[i].voids) {
                if (!v.railing) continue;
                const std::optional<floorvoid::Span> span = floorvoid::voidSpan(plan, i, v);
                if (!span || input.floorIndex < span->bottom || input.floorIndex > span->top) continue;
                addRail(input, floor, v, out);
            }
        }
        return out;
    }

private:
    // The rail of one void on this floor, with its assets where they fit.
    static void addRail(const PartInput& input, const Floor& floor, const FloorVoid& v, PartOutput& out)
    {
        const RailingStyle* style = floorvoid::voidRailingStyle(v);
        if (!style) return;
        const std::vector<std::vector<RailingRun>> lines = railLines(input.project->plan, floor, v, *input.levels);
        if (lines.empty()) return;
        const RailBoxes boxes = railBoxes(lines, v.railingHeight);
        railing::LeaveOut leaveOut;
        if (v.postAsset) {
            leaveOut.posts = !partassets::takeFit(
                fitPartAsset(input, v.id, "void_railing", "post", v.postAsset, PartAssetFit::Post, boxes.posts), out);
        }
        if (v.panelAsset) {
            leaveOut.infill = !partassets::takeFit(
                fitPartAsset(input, v.id, "void_railing", "panel", v.panelAsset, PartAssetFit::Panel, boxes.panels), out);
        }
        BuildPart part;
        part.object = floor.id + "_" + v.id + "_VoidRailing";
        part.kind = "void_railing";
        part.id = v.id;
        part.bevel = false; // glass and cables are thinner than the build's bevel
        const std::string railSlot = partSlot(*input.project, Surface::Railing, v.railingMaterial).slot;
        const std::string glassSlot = partSlot(*input.project, Surface::Glass, v.glassMaterial).slot;
        for (const std::vector<RailingRun>& runs : lines) railing::addRuns(part, runs, *style, v.railingHeight, railSlot, glassSlot, leaveOut);
        if (!part.prisms.empty() || !part.sweeps.empty() || !part.collision.empty()) out.parts.push_back(std::move(part));
    }
};

const PartMakerRegistrar registrar(std::make_unique<VoidRailingParts>());

}

}
