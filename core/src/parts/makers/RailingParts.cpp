#include "plynth/core/BuildParts.h"
#include "plynth/core/Railings.h"

#include "railings/RailingPlace.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth {

namespace {

// A problem of a railing found before the build starts.
BuildProblem railingProblem(const Floor& floor, const Railing& railing, std::string code, std::string message)
{
    return {std::move(code), BuildSeverity::Warning, std::move(message), floor.id, railing.id, std::string(kCheckStep)};
}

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
            const RailingStyle* style = findRailingStyle(railing.style);
            if (!style) {
                out.problems.push_back(railingProblem(floor, railing, "railing_style_unknown",
                                                      "Railing " + railing.id + " uses the railing style " + railing.style +
                                                          ", which is not installed, so it is built with posts and rails."));
                style = findRailingStyle("posts_rails");
                if (!style) continue;
            }
            if (railing.host && !findDeck(floor, *railing.host)) {
                out.problems.push_back(railingProblem(floor, railing, "railing_host_missing",
                                                      "Railing " + railing.id + " stood on deck " + *railing.host +
                                                          ", which is gone, so it stands on its base height."));
            }
            const std::vector<RailingRun> runs = railingRuns(input.project->plan, floor, railing, levels);
            BuildPart part = railingPart(*input.project, floor, railing, *style, runs);
            if (!part.prisms.empty() || !part.sweeps.empty()) out.parts.push_back(std::move(part));
        }
        return out;
    }

private:
    // The part of one railing from its runs.
    static BuildPart railingPart(const Project& project, const Floor& floor, const Railing& railing, const RailingStyle& style,
                                 const std::vector<RailingRun>& runs)
    {
        BuildPart part;
        part.object = floor.id + "_" + railing.id + "_Railing";
        part.kind = "railing";
        part.id = railing.id;
        part.bevel = false; // cables and glass are thinner than the build's bevel
        if (runs.empty()) return part;
        const std::string railSlot = partSlot(project, Surface::Railing, railing.material).slot;
        const std::string glassSlot = partSlot(project, Surface::Glass, railing.glassMaterial).slot;
        railing::addRuns(part, runs, style, railing.height, railSlot, glassSlot);
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<RailingMaker>());

}

}
