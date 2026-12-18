#include "../CatalogCommon.h"
#include "../Common.h"
#include "../EngineOption.h"
#include "../LinkCommon.h"
#include "../SessionKeeper.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildCheck.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Blender.h>
#include <plynth/core/OpenInBlender.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct BuildOptions {
    std::string what;
    std::string project;
    std::string library;
    BlenderOption blender;
    std::string engine;
    bool quiet = false;
    bool check = false;
    bool noSync = false;
    bool dryRun = false;
    bool full = false;
    bool noReuse = false;
};

// Writes one progress line: {"progress": {"stage", "step", "index", "count", "message"}}.
void writeProgress(std::ostream& out, std::string_view stage, const BlenderProgress& step,
                   const std::string& message) {
    Json inner = Json::object();
    inner["stage"] = std::string(stage);
    inner["step"] = step.step;
    inner["index"] = step.index;
    inner["count"] = step.count;
    inner["message"] = message;
    Json line = Json::object();
    line["progress"] = std::move(inner);
    out << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    out.flush();
}

// The sentence shown for a stage that has no worker step.
std::string stageMessage(BuildStage stage) {
    switch (stage) {
    case BuildStage::Preparing:
        return "Checking the plan";
    case BuildStage::Finishing:
        return "Writing the report";
    case BuildStage::Blender:
    case BuildStage::Done:
        break;
    }
    return "Done";
}

// Opens the library when it can be opened. Any failure means no library: the items are then reported
// as no_library instead of the command being refused.
bool tryOpenCatalog(const std::string& command, const RunContext& context, const std::string& libraryOption,
                    OpenedCatalog& opened) {
    Answer ignored;
    return openCatalog(command, context, libraryOption, opened, ignored);
}

// Reports the problems of a build without running Blender or writing anything, through the same check as the
// app's Check build.
Answer buildCheck(const std::string& command, const Project& project, const OpenedCatalog* opened) {
    const std::optional<LibraryPaths> library =
        opened != nullptr ? std::optional<LibraryPaths>(opened->paths) : std::nullopt;
    const BuildCheck check = checkBuild(project, library);
    if (!check.status.ok()) {
        return failure(command, check.status);
    }
    return success(command, buildCheckToJson(check));
}

// Answers with the last build report, read from build/build.json.
Answer buildReport(const RunContext& context, const BuildOptions& options) {
    const std::string command = "build";
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const BuildReportRead read = readBuildReport(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    return success(command, buildReportToJson(read.report));
}

// Opens build/building.blend in Blender, or with --dry-run says what would open.
Answer buildOpen(const RunContext& context, const BuildOptions& options) {
    const std::string command = "build open";
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    const OpenBuildResult opened =
        openBuildInBlender(folder, loaded.settings, blenderOptionPath(context, options.blender), options.dryRun);
    if (!opened.status.ok()) {
        return failure(command, opened.status);
    }
    Json result = Json::object();
    result["blend_file"] = pathToUtf8(opened.blendFile);
    result["blender"] = pathToUtf8(opened.blender);
    result["started"] = opened.started;
    result["dry_run"] = options.dryRun;
    return success(command, std::move(result));
}

}

// Asks the build or export running on a project, from the app or another command, to stop. Shared with export.
Answer cancelRunning(const std::string& command, const RunContext& context, const std::string& projectOption) {
    const std::filesystem::path folder = resolveProjectFolder(context, projectOption);
    if (!isProjectFolder(folder)) {
        return failure(command, fail(ErrorCode::NotAProject, "The folder " + pathToUtf8(folder) + " holds no project."));
    }
    Json result = Json::object();
    result["requested"] = requestCancel(folder);
    return success(command, std::move(result));
}

namespace {

// Builds the project in Blender, or only checks it with --check.
Answer buildProject(const RunContext& context, const BuildOptions& options) {
    if (options.what == "report") {
        return buildReport(context, options);
    }
    if (options.what == "open") {
        return buildOpen(context, options);
    }
    if (options.what == "cancel") {
        return cancelRunning("build", context, options.project);
    }
    const std::string command = "build";
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const Status buildable = checkBuildable(document.plan());
    if (!buildable.ok()) {
        return failure(command, buildable);
    }

    OpenedCatalog opened;
    const bool haveLibrary = tryOpenCatalog(command, context, options.library, opened);
    if (options.check) {
        return buildCheck(command, document.project(), haveLibrary ? &opened : nullptr);
    }

    if (!haveLibrary) {
        const SettingsLoad loaded = loadSettings();
        if (!loaded.status.ok()) {
            return failure(command, loaded.status);
        }
        opened.settings = loaded.settings;
    }
    const std::optional<BuildEngine> engine = chooseEngine(command, options.engine, opened.settings, failed);
    if (!engine) {
        return failed;
    }
    const bool native = *engine == BuildEngine::Native;
    BlenderChoice choice;
    choice = chooseBlender(blenderOptionPath(context, options.blender), opened.settings);
    // The native engine only uses Blender to convert library assets once, so a missing Blender is not an error.
    if (!native && !choice.status.ok()) {
        return failure(command, choice.status);
    }
    if (native && !choice.status.ok()) {
        choice = BlenderChoice{};
    }

    BuildRequest request;
    request.projectFolder = folder;
    request.project = document.project();
    if (haveLibrary) {
        request.library = opened.paths;
    }
    request.engine = *engine;
    request.blender = choice.install;
    request.full = options.full;
    request.reuse = !options.noReuse;

    std::ostream* progress = options.quiet ? nullptr : context.progress;
    std::optional<BuildStage> lastStage;
    const auto onProgress = [&](const BuildProgress& step) {
        if (progress == nullptr) {
            return;
        }
        if (step.stage == BuildStage::Blender) {
            if (step.blender.index < 1) {
                return;
            }
            writeProgress(*progress, buildStageName(step.stage), step.blender, step.blender.message);
        } else if (!lastStage || *lastStage != step.stage) {
            writeProgress(*progress, buildStageName(step.stage), BlenderProgress{}, stageMessage(step.stage));
        }
        lastStage = step.stage;
    };
    const SessionKeeper keeper(folder);
    const BuildReport report = runBuild(request, onProgress, stopToken(context));
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    Answer answer = success(command, buildReportToJson(report));
    for (const BuildProblem& problem : report.problems) {
        answer.warnings.push_back({problem.code, problem.message});
    }
    if (!options.noSync) {
        EngineLinkRequest sync;
        sync.engine = *engine;
        sync.projectFolder = folder;
        sync.project = document.project();
        sync.blender = choice.install;
        if (haveLibrary) {
            sync.library = opened.paths;
        } else if (options.library.empty() && opened.settings.library) {
            sync.library = libraryPaths(*opened.settings.library);
            registerShapesOf(*sync.library);
        }
        addLinkSync(answer, sync, progress, stopToken(context));
    }
    return answer;
}

}

std::vector<CommandSpec> buildCommands() {
    CommandSpec build;
    build.words = {"build"};
    build.description = "Build the project in Blender, or with --engine native in the native engine (preview, no Blender): walls, openings, floors, ceilings, furniture and "
                        "generators. With --check, only list the problems. After a good build, every engine link with a linked "
                        "project updates it when its editor is open, unless --no-sync is given. 'build report' shows the "
                        "last report, 'build open' opens it in Blender and 'build cancel' stops a running build.";
    build.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<BuildOptions>();
        sub.add_option("what", options->what,
                       "Use 'report' to show the last build report, 'open' to open the last build in Blender, or 'cancel' to stop "
                       "the build running on the project.")
            ->check(CLI::IsMember({"report", "open", "cancel"}));
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        addEngineOption(sub, options->engine);
        sub.add_flag("--quiet", options->quiet, "Write no progress lines to standard error.");
        sub.add_flag("--check", options->check, "List the problems without running Blender or writing anything.");
        sub.add_flag("--dry-run", options->dryRun, "With 'open', start nothing and say what would open.");
        sub.add_flag("--full", options->full,
                     "Build everything. Without it, a build after a small edit makes only the floors that changed again.");
        sub.add_flag("--no-reuse", options->noReuse,
                     "Make everything again: keep no earlier build and use no cached step results.");
        sub.add_flag("--no-sync", options->noSync,
                     "Do not update the linked game engine editors after the build.");
        return [options](const RunContext& context) { return buildProject(context, *options); };
    };
    return {build};
}

}
