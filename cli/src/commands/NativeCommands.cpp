#include "../CatalogCommon.h"
#include "../Common.h"
#include "../LinkCommon.h"
#include "../SessionKeeper.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Build.h>
#include <plynth/core/BuildCheck.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/Settings.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/LibraryGlb.h>
#include <plynth/core/native/NativeBuild.h>
#include <plynth/core/native/Parity.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct ConvertOptions {
    std::string asset;
    std::string library;
    BlenderOption blender;
    bool all = false;
    bool quiet = false;
};

struct ParityOptions {
    std::string folder;
    std::string project;
    std::string library;
    BlenderOption blender;
    bool quiet = false;
};

// Writes one progress line: {"progress": {"stage", "done", "total", "message"}}.
void writeConvertProgress(std::ostream& out, int done, int total) {
    Json inner = Json::object();
    inner["stage"] = "convert";
    inner["done"] = done;
    inner["total"] = total;
    inner["message"] = "Converted " + std::to_string(done) + " of " + std::to_string(total);
    Json line = Json::object();
    line["progress"] = std::move(inner);
    out << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    out.flush();
}

// Writes one progress line for a stage of the parity run.
void writeStageProgress(std::ostream* out, const std::string& stage, const std::string& message) {
    if (out == nullptr) {
        return;
    }
    Json inner = Json::object();
    inner["stage"] = stage;
    inner["message"] = message;
    Json line = Json::object();
    line["progress"] = std::move(inner);
    *out << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    out->flush();
}

// Milliseconds since a start time.
long long msSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// {"step", "ms"} for one timed step.
Json stepJson(const std::string& step, long long ms) {
    Json json = Json::object();
    json["step"] = step;
    json["ms"] = ms;
    return json;
}

// The Blender for a conversion, when one can be found. A .blend asset needs it; every other kind converts without.
// An explicit --blender that cannot be used is refused, as everywhere else.
bool convertBlender(const std::string& command, const RunContext& context, const ConvertOptions& options,
                    const MachineSettings& settings, std::optional<BlenderInstall>& install, Answer& failed) {
    const BlenderChoice choice = chooseBlender(blenderOptionPath(context, options.blender), settings, stopToken(context));
    if (choice.status.ok()) {
        install = choice.install;
        return true;
    }
    if (options.blender.given()) {
        failed = failure(command, choice.status);
        return false;
    }
    return true;
}

// Converts one asset, or with --all every asset that is missing or stale, into asset.glb and its textures.
Answer libraryConvert(const RunContext& context, const ConvertOptions& options) {
    const std::string command = "library convert";
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (options.all == !options.asset.empty()) {
        return badArguments(command, "bad_arguments", "Give an asset id, or --all for every asset that needs it.");
    }
    if (!options.all && !checkIdArgument(command, options.asset, failed)) {
        return failed;
    }
    OpenedCatalog opened;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    std::optional<BlenderInstall> blender;
    if (!convertBlender(command, context, options, opened.settings, blender, failed)) {
        return failed;
    }

    const auto start = std::chrono::steady_clock::now();
    Json result = Json::object();
    Json steps = Json::array();
    Answer answer;
    if (options.all) {
        std::ostream* progress = options.quiet ? nullptr : context.progress;
        const auto onProgress = [&](int done, int total) {
            if (progress != nullptr) {
                writeConvertProgress(*progress, done, total);
            }
        };
        const LibraryConvertOutcome outcome = convertLibraryToGlb(opened.paths, blender, onProgress, stopToken(context));
        if (!outcome.status.ok()) {
            return failure(command, outcome.status);
        }
        result["converted"] = outcome.converted;
        result["current"] = outcome.current;
        Json failedList = Json::array();
        for (const auto& [id, message] : outcome.failed) {
            failedList.push_back(Json{{"asset", id}, {"message", message}});
        }
        result["failed"] = std::move(failedList);
        steps.push_back(stepJson("convert", msSince(start)));
        result["steps"] = std::move(steps);
        answer = success(command, std::move(result));
        for (const auto& [id, message] : outcome.failed) {
            answer.warnings.push_back({"convert_failed", id + ": " + message});
        }
        return answer;
    }

    const AssetConvertOutcome outcome = convertAssetToGlb(opened.paths, options.asset, blender, stopToken(context));
    if (!outcome.status.ok()) {
        return failure(command, outcome.status);
    }
    result["asset"] = options.asset;
    result["manifest"] = assetGlbManifestToJson(outcome.manifest);
    steps.push_back(stepJson("convert", msSince(start)));
    result["steps"] = std::move(steps);
    answer = success(command, std::move(result));
    for (const std::string& warning : outcome.warnings) {
        answer.warnings.push_back({"convert_warning", warning});
    }
    return answer;
}

// Adds every mesh, material and instance of one scene to another, keeping mesh and material sharing by hash and key.
void mergeScene(NativeScene& into, const NativeScene& from) {
    std::vector<std::size_t> meshIndex;
    for (const NativeMesh& mesh : from.meshes) {
        meshIndex.push_back(addSceneMesh(into, mesh));
    }
    for (const NativeMaterial& material : from.materials) {
        const bool known = std::ranges::any_of(into.materials, [&](const NativeMaterial& other) {
            return other.key == material.key;
        });
        if (!known) {
            into.materials.push_back(material);
        }
    }
    for (NativeInstance instance : from.instances) {
        instance.mesh = meshIndex.at(instance.mesh);
        into.instances.push_back(std::move(instance));
    }
    if (into.floors.empty()) {
        into.floors = from.floors;
    }
    into.others.insert(into.others.end(), from.others.begin(), from.others.end());
}

// Builds the project in Blender, exports it as GLB and reads the files back as one scene.
Answer blenderScene(const std::string& command, const RunContext& context, const std::filesystem::path& folder,
                    const Project& project, const std::optional<LibraryPaths>& library,
                    const BlenderChoice& choice, NativeScene& scene, std::vector<Json>& steps) {
    BuildRequest build;
    build.projectFolder = folder;
    build.project = project;
    build.library = library;
    build.blender = choice.install;
    build.addonSource = blenderUserFolders(choice.install).extensions;
    build.full = true;
    build.reuse = false;
    build.engine = BuildEngine::Blender;
    auto start = std::chrono::steady_clock::now();
    const BuildReport built = runBuild(build, {}, stopToken(context));
    steps.push_back(stepJson("blender_build", msSince(start)));
    if (!built.status.ok()) {
        return failure(command, built.status);
    }

    ExportRequest request;
    request.projectFolder = folder;
    request.project = project;
    request.library = library;
    request.blender = choice.install;
    request.engine = BuildEngine::Blender;
    request.format = std::string(kGlbFormatId);
    request.settings.force = true;
    request.reuse = false;
    start = std::chrono::steady_clock::now();
    const ExportReport exported = runExport(request, {}, stopToken(context));
    steps.push_back(stepJson("blender_export", msSince(start)));
    if (!exported.status.ok()) {
        return failure(command, exported.status);
    }

    start = std::chrono::steady_clock::now();
    bool any = false;
    for (const std::filesystem::path& file : exported.files) {
        if (file.extension() != ".glb") {
            continue;
        }
        const GlbRead read = readGlb(file);
        if (!read.status.ok()) {
            return failure(command, read.status);
        }
        mergeScene(scene, read.scene);
        any = true;
    }
    steps.push_back(stepJson("blender_read", msSince(start)));
    if (!any) {
        return failure(command, fail(ErrorCode::NotFound, "The Blender export wrote no GLB file to compare."));
    }
    return success(command, Json::object());
}

// Builds a project both ways and compares the two scenes part kind by part kind (native/Parity.h). The Blender build
// runs last, so the project's last build stays the Blender one. Pictures need the Blender render task and are not
// part of this answer yet.
Answer parityRun(const RunContext& context, const ParityOptions& options) {
    const std::string command = "parity";
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    const std::filesystem::path folder =
        options.folder.empty() ? resolveProjectFolder(context, options.project) : userPath(context, options.folder);
    Document document;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const Status buildable = checkBuildable(document.plan());
    if (!buildable.ok()) {
        return failure(command, buildable);
    }
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    std::optional<LibraryPaths> library;
    if (!linkLibrary(command, context, options.library, library, failed)) {
        return failed;
    }
    const BlenderChoice choice = chooseBlender(blenderOptionPath(context, options.blender), loaded.settings);
    if (!choice.status.ok()) {
        return failure(command, choice.status);
    }

    std::ostream* progress = options.quiet ? nullptr : context.progress;
    std::vector<Json> steps;
    const SessionKeeper keeper(folder);

    writeStageProgress(progress, "native", "Building with the native engine");
    BuildRequest native;
    native.projectFolder = folder;
    native.project = document.project();
    native.library = library;
    native.engine = BuildEngine::Native;
    native.full = true;
    native.reuse = false;
    auto start = std::chrono::steady_clock::now();
    const BuildReport nativeReport = runBuild(native, {}, stopToken(context));
    steps.push_back(stepJson("native_build", msSince(start)));
    if (!nativeReport.status.ok()) {
        return failure(command, nativeReport.status);
    }
    start = std::chrono::steady_clock::now();
    const GlbRead nativeRead = readGlb(nativeReport.glbFile);
    steps.push_back(stepJson("native_read", msSince(start)));
    if (!nativeRead.status.ok()) {
        return failure(command, nativeRead.status);
    }

    writeStageProgress(progress, "blender", "Building and exporting with Blender");
    NativeScene blender;
    const Answer blenderAnswer =
        blenderScene(command, context, folder, document.project(), library, choice, blender, steps);
    if (!blenderAnswer.ok) {
        return blenderAnswer;
    }

    writeStageProgress(progress, "compare", "Comparing the two builds");
    start = std::chrono::steady_clock::now();
    const ParityReport report = compareScenes(blender, nativeRead.scene);
    steps.push_back(stepJson("compare", msSince(start)));

    Json result = parityReportToJson(report);
    result["pictures"] = "not_run";
    result["steps"] = Json(steps);
    Answer answer = success(command, std::move(result));
    for (const std::string& kind : report.failedKinds) {
        answer.warnings.push_back({"parity_failed", "The part kind '" + kind + "' differs between the two builds."});
    }
    return answer;
}

}

std::vector<CommandSpec> nativeCommands() {
    CommandSpec convert;
    convert.words = {"library", "convert"};
    convert.description =
        "Convert library assets to a cached GLB with its textures (asset.glb), once, so a build, an export and a "
        "send never open a .blend. Give an asset id, or --all for every asset that is missing or out of date. The "
        "source file is never removed. Only .blend and .usd assets need Blender. Answers with the counts and the "
        "time taken.";
    convert.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ConvertOptions>();
        sub.add_option("asset", options->asset, "The asset id to convert.");
        sub.add_flag("--all", options->all, "Convert every asset that is missing or out of date.");
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_flag("--quiet", options->quiet, "Write no progress lines to standard error.");
        return [options](const RunContext& context) { return libraryConvert(context, *options); };
    };

    CommandSpec parity;
    parity.words = {"parity"};
    parity.description =
        "Build the project with the native engine and with Blender and compare the two part kind by part kind: "
        "counts, bounds, distance between surfaces, UV overlap, texel density and hard edges. Needs Blender. The "
        "project's last build stays the Blender one. Answers with every check, the kinds that passed and the kinds "
        "that failed, and the time of each step.";
    parity.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ParityOptions>();
        sub.add_option("folder", options->folder, "The project folder. Default: --project, else the current folder.")
            ->type_name("folder");
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_flag("--quiet", options->quiet, "Write no progress lines to standard error.");
        return [options](const RunContext& context) { return parityRun(context, *options); };
    };
    return {convert, parity};
}

}
