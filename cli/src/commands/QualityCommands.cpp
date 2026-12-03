#include "../Common.h"

#include <plynth/core/QualityTargets.h>

#include <memory>
#include <string>

namespace plynth::cli {

namespace {

// Lists every quality target with its numbers, the full one first. "default" names the target a project has
// when none was picked.
Answer qualityTargets(const RunContext&) {
    Json targets = Json::array();
    for (const QualityTarget* target : allQualityTargets()) {
        targets.push_back(qualityTargetToJson(*target));
    }
    Json result = Json::object();
    result["default"] = std::string(kFullQualityTarget);
    result["targets"] = std::move(targets);
    return success("quality targets", std::move(result));
}

}

std::vector<CommandSpec> qualityCommands() {
    CommandSpec targets;
    targets.words = {"quality", "targets"};
    targets.description = "List the quality targets a project can export for, with the texture caps, counts, Nanite, "
                          "distance versions, collision and packing of each. Pick one with 'project set --quality-target'.";
    targets.setup = [](CLI::App& sub) -> Handler {
        auto json = std::make_shared<bool>(false);
        sub.add_flag("--json", *json, "Accepted for scripts. Every answer is JSON.");
        return [json](const RunContext& context) { return qualityTargets(context); };
    };
    return {targets};
}

}
