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
#include <plynth/core/native/NativeOverlap.h>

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


struct OverlapsOptions {
    std::string file;
};

// Reads a built building (building.glb) and lists the faces of different parts that lie in one plane and face one
// way, which flicker when drawn.
Answer overlapsRun(const RunContext& context, const OverlapsOptions& options) {
    const std::string command = "overlaps";
    GlbReadOptions readOptions;
    readOptions.skipKinds = OverlapOptions{}.skipKinds;
    const GlbRead read = readGlb(userPath(context, options.file), readOptions);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    const OverlapReport report = findOverlaps(read.scene);
    Json result = Json::object();
    result["triangles"] = report.triangles;
    result["overlapping_triangle_pairs"] = report.overlapping;
    result["area"] = report.area;
    std::vector<Json> kinds;
    for (const auto& k : report.kindPairs) {
        Json item = Json::object();
        item["kinds"] = k.first;
        item["area"] = k.second;
        kinds.push_back(std::move(item));
    }
    result["kinds"] = Json(kinds);
    std::vector<Json> pairs;
    for (const OverlapPair& p : report.pairs) {
        Json item = Json::object();
        item["a"] = p.objectA;
        item["kind_a"] = p.kindA;
        item["b"] = p.objectB;
        item["kind_b"] = p.kindB;
        item["area"] = p.area;
        item["height"] = p.height;
        item["horizontal"] = p.horizontal;
        item["normal"] = Json(std::vector<Json>(p.normal.begin(), p.normal.end()));
        item["faces"] = p.faces;
        item["bounds"] = Json(std::vector<Json>(p.bounds.begin(), p.bounds.end()));
        pairs.push_back(std::move(item));
    }
    result["pairs"] = Json(pairs);
    return success(command, std::move(result));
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

    CommandSpec overlaps;
    overlaps.words = {"overlaps"};
    overlaps.description =
        "Read a built building (a building.glb) and list the faces of different parts that lie in the same plane, face "
        "the same way and cover the same ground. Those faces flicker through each other when drawn. Answers with the "
        "totals, the area for each pair of part kinds and the largest pairs.";
    overlaps.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<OverlapsOptions>();
        sub.add_option("file", options->file, "The building.glb file.")->required()->type_name("file");
        return [options](const RunContext& context) { return overlapsRun(context, *options); };
    };
    return {convert, overlaps};
}

}
