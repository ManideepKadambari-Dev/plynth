#include "plynth/core/BuildParts.h"
#include "plynth/core/Railings.h"

#include "railings/RailingAssetUse.h"
#include "railings/RailingPlace.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth {

namespace {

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
            if (!part.prisms.empty() || !part.sweeps.empty()) out.parts.push_back(std::move(part));
        }
        return out;
    }

private:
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
