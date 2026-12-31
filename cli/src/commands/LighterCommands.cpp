#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/native/AssetOptimize.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace plynth::cli {

namespace {

struct LighterOptions {
    std::string id;
    std::string library;
    LighterSettings settings;
    bool all = false;
    bool remove = false;
    bool quiet = false;
};

// The word for the state of a lighter copy.
std::string stateName(LighterState state) {
    switch (state) {
    case LighterState::Made: return "made";
    case LighterState::Accepted: return "accepted";
    case LighterState::Stale: return "stale";
    case LighterState::None: break;
    }
    return "none";
}

// Rounds to a thousandth so answers do not carry floating point noise.
double rounded(double value) {
    return std::round(value * 1000.0) / 1000.0;
}

// The entry the lighter commands share. "copy" is null when none was made.
Json lighterEntry(const std::string& id, const LighterInfo& info) {
    Json entry = Json::object();
    entry["asset"] = id;
    entry["state"] = stateName(info.state);
    entry["heavy"] = info.heavy;
    entry["in_use"] = info.state == LighterState::Accepted ? kLighterGlbFileName : "asset.glb";
    entry["original"] = Json{{"triangles", info.originalTriangles}, {"bytes", info.originalBytes}};
    if (info.state == LighterState::None) {
        entry["copy"] = nullptr;
        return entry;
    }
    Json copy = Json::object();
    copy["triangles"] = info.lighterTriangles;
    copy["bytes"] = info.lighterBytes;
    copy["distance_mm"] = info.settings.distanceMm;
    copy["normal_degrees"] = info.settings.normalDegrees;
    copy["uv_shift_mm"] = info.settings.uvShiftMm;
    copy["worst_distance_mm"] = rounded(info.worstDistanceMm);
    copy["seconds"] = rounded(info.seconds);
    entry["copy"] = std::move(copy);
    return entry;
}

// Checks the id and opens the library.
bool openFor(const std::string& command, const RunContext& context, const LighterOptions& options, OpenedCatalog& opened, Answer& failed) {
    return checkIdArgument(command, options.id, failed) && openCatalog(command, context, options.library, opened, failed);
}

// The entry of one asset after a command.
Answer answerFor(const std::string& command, const OpenedCatalog& opened, const std::string& id) {
    const LighterInfo info = lighterInfo(opened.paths.root, id);
    if (!info.status.ok()) {
        return failure(command, info.status);
    }
    return success(command, lighterEntry(id, info));
}

// Lists the heavy assets and those with a lighter copy, the heaviest first. With --all every asset.
Answer lighterList(const RunContext& context, const LighterOptions& options) {
    const std::string command = "assets lighter list";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    std::vector<std::pair<std::string, LighterInfo>> found;
    for (const AssetRecord& record : opened.catalog->search(AssetQuery{})) {
        LighterInfo info = lighterInfo(opened.paths.root, record.id);
        if (info.status.ok() && (options.all || info.heavy || info.state != LighterState::None)) {
            found.emplace_back(record.id, std::move(info));
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
        return a.second.originalTriangles > b.second.originalTriangles;
    });
    int heavy = 0;
    Json assets = Json::array();
    for (const auto& [id, info] : found) {
        heavy += info.heavy ? 1 : 0;
        assets.push_back(lighterEntry(id, info));
    }
    Json result = Json::object();
    result["count"] = assets.size();
    result["heavy"] = heavy;
    result["heavy_from_triangles"] = kHeavyAssetTriangles;
    result["assets"] = std::move(assets);
    return success(command, std::move(result));
}

// Shows one asset's lighter copy.
Answer lighterShow(const RunContext& context, const LighterOptions& options) {
    const std::string command = "assets lighter show";
    OpenedCatalog opened;
    Answer failed;
    if (!openFor(command, context, options, opened, failed)) {
        return failed;
    }
    return answerFor(command, opened, options.id);
}

// Writes one progress line: {"progress": {"stage", "done", "total", "message"}}, done out of 100.
void writeLighterProgress(std::ostream& out, int done) {
    Json inner = Json::object();
    inner["stage"] = "lighter";
    inner["done"] = done;
    inner["total"] = 100;
    inner["message"] = "Making the lighter copy, " + std::to_string(done) + " percent";
    Json line = Json::object();
    line["progress"] = std::move(inner);
    out << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    out.flush();
}

// Makes the lighter copy of an asset. Nothing uses it until it is accepted.
Answer lighterMake(const RunContext& context, const LighterOptions& options) {
    const std::string command = "assets lighter make";
    OpenedCatalog opened;
    Answer failed;
    if (!openFor(command, context, options, opened, failed)) {
        return failed;
    }
    std::mutex mutex;
    int told = -1;
    std::ostream* progress = options.quiet ? nullptr : context.progress;
    std::function<void(double)> onProgress;
    if (progress != nullptr) {
        onProgress = [&](double part) {
            const int done = static_cast<int>(part * 100.0);
            const std::lock_guard<std::mutex> lock(mutex);
            if (done > told) {
                told = done;
                writeLighterProgress(*progress, done);
            }
        };
    }
    const LighterInfo info = makeLighterCopy(opened.paths.root, options.id, options.settings, onProgress, stopToken(context));
    if (!info.status.ok()) {
        return failure(command, info.status);
    }
    return success(command, lighterEntry(options.id, info));
}

// Uses the lighter copy from now on.
Answer lighterAccept(const RunContext& context, const LighterOptions& options) {
    const std::string command = "assets lighter accept";
    OpenedCatalog opened;
    Answer failed;
    if (!openFor(command, context, options, opened, failed)) {
        return failed;
    }
    if (const Status status = acceptLighterCopy(opened.paths.root, options.id); !status.ok()) {
        return failure(command, status);
    }
    return answerFor(command, opened, options.id);
}

// Uses the original again.
Answer lighterOriginal(const RunContext& context, const LighterOptions& options) {
    const std::string command = "assets lighter original";
    OpenedCatalog opened;
    Answer failed;
    if (!openFor(command, context, options, opened, failed)) {
        return failed;
    }
    if (const Status status = useOriginalAsset(opened.paths.root, options.id, options.remove); !status.ok()) {
        return failure(command, status);
    }
    return answerFor(command, opened, options.id);
}

// Adds the asset id every command but the list takes.
void addAssetArgument(CLI::App& sub, LighterOptions& options) {
    sub.add_option("asset", options.id, "The asset id.")->required()->type_name("id");
    addLibraryOption(sub, options.library);
}

}

std::vector<CommandSpec> lighterCommands() {
    CommandSpec list;
    list.words = {"assets", "lighter", "list"};
    list.description = "List the heavy assets (500000 triangles or more) and every asset with a lighter copy, the heaviest first.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LighterOptions>();
        addLibraryOption(sub, options->library);
        sub.add_flag("--all", options->all, "List every asset.");
        return [options](const RunContext& context) { return lighterList(context, *options); };
    };

    CommandSpec make;
    make.words = {"assets", "lighter", "make"};
    make.description =
        "Make a copy of an asset with fewer triangles that looks the same, beside the original. Nothing uses it until "
        "it is accepted. The original is never changed.";
    make.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LighterOptions>();
        addAssetArgument(sub, *options);
        sub.add_option("--distance", options->settings.distanceMm, "Millimetres the surface may move, 0.05 to 2. Default 0.15.")
            ->type_name("mm");
        sub.add_option("--normal", options->settings.normalDegrees, "Degrees the shading may turn, up to 90. Default 4.")
            ->type_name("degrees");
        sub.add_option("--uv-shift", options->settings.uvShiftMm, "Millimetres a texture may slide over the surface, up to 50. Default 0.5.")
            ->type_name("mm");
        sub.add_flag("--quiet", options->quiet, "Write no progress lines to standard error.");
        return [options](const RunContext& context) { return lighterMake(context, *options); };
    };

    CommandSpec show;
    show.words = {"assets", "lighter", "show"};
    show.description = "Show an asset's triangles and file size beside those of its lighter copy, and which one is in use.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LighterOptions>();
        addAssetArgument(sub, *options);
        return [options](const RunContext& context) { return lighterShow(context, *options); };
    };

    CommandSpec accept;
    accept.words = {"assets", "lighter", "accept"};
    accept.description = "Use the lighter copy of an asset in builds, exports, sends and the 3D view from now on.";
    accept.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LighterOptions>();
        addAssetArgument(sub, *options);
        return [options](const RunContext& context) { return lighterAccept(context, *options); };
    };

    CommandSpec original;
    original.words = {"assets", "lighter", "original"};
    original.description = "Use the original of an asset again. Its lighter copy is kept unless --remove is given.";
    original.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LighterOptions>();
        addAssetArgument(sub, *options);
        sub.add_flag("--remove", options->remove, "Delete the lighter copy too.");
        return [options](const RunContext& context) { return lighterOriginal(context, *options); };
    };
    return {list, make, show, accept, original};
}

}
