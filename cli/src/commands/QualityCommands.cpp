#include "../Common.h"

#include <plynth/core/QualityCheck.h>
#include <plynth/core/QualityTargets.h>

#include <memory>
#include <string>
#include <vector>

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

// The options of 'check'.
struct CheckArgs {
    std::string project;
    std::vector<std::string> target; // empty, or one id; '--target' alone means the project's target
    bool json = false;
};

// Scores the last export against the project's quality target or the one given, and says what to fix.
Answer checkExport(const CheckArgs& args, const RunContext& context) {
    const std::string command = "check";
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const std::string asked = args.target.empty() ? std::string() : args.target.front();
    const LastExportScore checked = scoreLastExport(folder, document.project().settings, asked);
    if (!checked.status.ok()) {
        return failure(command, checked.status);
    }
    Json result = qualityScoreToJson(checked.score);
    result["target_name"] = checked.targetName;
    result["summary"] = qualityScoreWords(checked.score.score);
    result["project_target"] = document.project().settings.qualityTarget;
    result["export_target"] = checked.exportTarget;
    result["exported"] = checked.exported;
    return success(command, std::move(result));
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

    CommandSpec check;
    check.words = {"check"};
    check.description = "Score the last export against a quality target from 0 to 100: texture memory, materials, draw "
                        "calls, triangles, missing maps and lightmap UVs, each with what to fix. Lossless fixes come "
                        "first; full size textures are never a problem for a target without a texture cap. Uses the "
                        "project's target unless --target names another. Export first; it reads export/.";
    check.setup = [](CLI::App& sub) -> Handler {
        auto args = std::make_shared<CheckArgs>();
        addProjectOption(sub, args->project);
        sub.add_option("--target", args->target,
                       "The quality target to score against, for example mobile. See 'quality targets'. Without an id, "
                       "or without the option, the project's target.")
            ->expected(0, 1)
            ->type_name("id");
        sub.add_flag("--json", args->json, "Accepted for scripts. Every answer is JSON.");
        return [args](const RunContext& context) { return checkExport(*args, context); };
    };
    return {targets, check};
}

}
