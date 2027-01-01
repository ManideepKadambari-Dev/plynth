#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Railings.h"

#include "parts/RoofsBelow.h"
#include "railings/RailingAssetUse.h"
#include "railings/RailingPlace.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth {

namespace {

constexpr double kOffSoffit = 0.005; // metres

// Makes one part per drawn railing: the pieces of its style along every run, and a collision box per run.
class RailingMaker final : public PartMaker {
public:
    std::string_view id() const override { return "railings"; }
    int order() const override { return 30; }
    std::vector<std::string> kinds() const override { return {"railing"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // The railings of one floor.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Floor& floor = *input.floor;
        static const std::vector<double> noLevels;
        const std::vector<double>& levels = input.levels ? *input.levels : noLevels;
        const std::vector<PlanArea> roofs =
            floor.railings.empty() ? std::vector<PlanArea>{} : parts::roofsBelow(input.project->plan, input.floorIndex);
        for (const Railing& railing : floor.railings) {
            for (BuildProblem& problem : railingProblems(floor, railing)) out.problems.push_back(std::move(problem));
            const RailingStyle* style = findRailingStyle(railing.style);
            if (!style) style = findRailingStyle("posts_rails");
            if (!style) continue;
            const std::vector<RailingRun> runs = railingRuns(input.project->plan, floor, railing, levels);
            const railing::RailingAssetUse assets = railing::railingAssetUse(floor, railing, input.asset);
            for (const BuildProblem& problem : assets.problems) out.problems.push_back(problem);
            railing::LeaveOut leaveOut;
            leaveOut.posts = assets.postSize.has_value();
            leaveOut.infill = assets.panelSize.has_value();
            BuildPart part = railingPart(*input.project, floor, railing, *style, runs, leaveOut);
            if (!railing.host) liftOffSoffit(part, runs, roofs);
            if (!part.prisms.empty() || !part.sweeps.empty()) out.parts.push_back(std::move(part));
        }
        return out;
    }

private:
    // Lifts the undersides of a railing that stands in the roof of the floor below a little. The roof's underside is at the
    // same height, so they would show through it from below. The lift stays hidden inside the roof.
    static void liftOffSoffit(BuildPart& part, const std::vector<RailingRun>& runs, const std::vector<PlanArea>& roofs)
    {
        const bool inRoof = std::any_of(runs.begin(), runs.end(), [&](const RailingRun& run) {
            for (const double f : {0.02, 0.5, 0.98}) {
                const Vec2 at{run.start.x + (run.end.x - run.start.x) * f, run.start.y + (run.end.y - run.start.y) * f};
                if (parts::inAnyArea(worldToPlan(at), roofs)) return true;
            }
            return false;
        });
        if (!inRoof) return;
        const double low = runs.front().start.z + kOffSoffit;
        for (PartPrism& prism : part.prisms) {
            if (prism.bottom < low && prism.top > low) prism.bottom = low;
        }
    }

    // The part of one railing from its runs.
    static BuildPart railingPart(const Project& project, const Floor& floor, const Railing& railing, const RailingStyle& style,
                                 const std::vector<RailingRun>& runs, railing::LeaveOut leaveOut)
    {
        BuildPart part;
        part.object = floor.id + "_" + railing.id + "_Railing";
        part.kind = "railing";
        part.id = railing.id;
        part.bevel = false; // cables and glass are thinner than the build's bevel
        if (runs.empty()) return part;
        const std::string railSlot = partSlot(project, Surface::Railing, railing.material).slot;
        const std::string glassSlot = partSlot(project, Surface::Glass, railing.glassMaterial).slot;
        railing::addRuns(part, runs, style, railing.height, railSlot, glassSlot, leaveOut);
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<RailingMaker>());

}

}
