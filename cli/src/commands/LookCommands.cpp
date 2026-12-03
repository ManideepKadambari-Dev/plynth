#include "../Common.h"

#include <plynth/core/LookSettings.h>
#include <plynth/core/commands/LookSettingsCommands.h>

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>

namespace plynth::cli {

namespace {

struct ShowOptions {
    std::string project;
};

struct SetOptions {
    std::string project;
    std::string weathering;
    std::optional<double> dirtHeight;
    std::string streaks;
    std::string edgeWear;
    std::optional<long long> seed;
    std::string bevel;
    std::string weightedNormals;
    std::string tilingBreakup;
};

// The look answer: the settings as saved and whether they change what Blender builds.
Json lookAnswer(const LookSettings& look) {
    Json result = Json::object();
    if (look.weathering) {
        const Weathering& w = *look.weathering;
        result["weathering"] = Json{{"amount", w.amount}, {"dirt_height", w.dirtHeight}, {"streaks", w.streaks},
                                    {"edge_wear", w.edgeWear}, {"seed", w.seed}};
    } else {
        result["weathering"] = nullptr;
    }
    result["bevel"] = look.bevel ? Json(*look.bevel) : Json(nullptr);
    result["weighted_normals"] = look.weightedNormals;
    result["tiling_breakup"] = look.tilingBreakup;
    result["changes_build"] = lookChangesBuild(look);
    return result;
}

// Reads on or off. Empty when the text is anything else.
std::optional<bool> parseSwitch(const std::string& text) {
    if (text == "on") {
        return true;
    }
    if (text == "off") {
        return false;
    }
    return std::nullopt;
}

// Reads a number, or none as empty. False when the text is neither.
bool parseNumberOrNone(const std::string& text, std::optional<double>& out) {
    if (text == "none") {
        out.reset();
        return true;
    }
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size()) {
        return false;
    }
    out = value;
    return true;
}

// Shows the look settings of the project.
Answer lookShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "look show";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    return success(command, lookAnswer(document.project().settings.look));
}

// Changes the look. What is left out stays. A weathering option other than --weathering turns weathering on
// with its defaults when it is off.
Answer lookSet(const RunContext& context, const SetOptions& o) {
    const std::string command = "look set";
    const bool weatheringDetail = o.dirtHeight || !o.streaks.empty() || !o.edgeWear.empty() || o.seed;
    if (o.weathering.empty() && !weatheringDetail && o.bevel.empty() && o.weightedNormals.empty() &&
        o.tilingBreakup.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --weathering, --dirt-height, --streaks, --edge-wear, --seed, --bevel, "
                            "--weighted-normals and --tiling-breakup.");
    }
    std::optional<double> amount;
    if (!o.weathering.empty() && !parseNumberOrNone(o.weathering, amount)) {
        return failure(command, fail(ErrorCode::InvalidValue,
                                     "--weathering must be an amount from 0.05 to 1 or none, not '" + o.weathering + "'."));
    }
    if (o.weathering == "none" && weatheringDetail) {
        return badArguments(command, "bad_arguments",
                            "--weathering none cannot go with --dirt-height, --streaks, --edge-wear or --seed.");
    }
    std::optional<double> bevel;
    if (!o.bevel.empty() && !parseNumberOrNone(o.bevel, bevel)) {
        return failure(command, fail(ErrorCode::InvalidValue,
                                     "--bevel must be a width in metres from 0.002 to 0.05 or none, not '" + o.bevel + "'."));
    }
    std::optional<bool> streaks;
    std::optional<bool> edgeWear;
    std::optional<bool> weighted;
    std::optional<bool> breakup;
    const auto readSwitch = [&](const std::string& text, const char* name, std::optional<bool>& out) -> std::optional<Answer> {
        if (text.empty()) {
            return std::nullopt;
        }
        out = parseSwitch(text);
        if (!out) {
            return failure(command, fail(ErrorCode::InvalidValue, std::string(name) + " must be on or off, not '" + text + "'."));
        }
        return std::nullopt;
    };
    if (auto bad = readSwitch(o.streaks, "--streaks", streaks)) return *bad;
    if (auto bad = readSwitch(o.edgeWear, "--edge-wear", edgeWear)) return *bad;
    if (auto bad = readSwitch(o.weightedNormals, "--weighted-normals", weighted)) return *bad;
    if (auto bad = readSwitch(o.tilingBreakup, "--tiling-breakup", breakup)) return *bad;
    if (o.seed && (*o.seed < 0 || *o.seed > kMaxWeatheringSeed)) {
        return failure(command, fail(ErrorCode::InvalidValue, "--seed must be a whole number from 0 to 2147483647."));
    }

    return editProject(command, context, o.project, [&](Document& document) {
        LookSettings look = document.project().settings.look;
        if (o.weathering == "none") {
            look.weathering.reset();
        } else if (amount || weatheringDetail) {
            Weathering w = look.weathering.value_or(Weathering{});
            w.amount = amount.value_or(w.amount);
            w.dirtHeight = o.dirtHeight.value_or(w.dirtHeight);
            w.streaks = streaks.value_or(w.streaks);
            w.edgeWear = edgeWear.value_or(w.edgeWear);
            if (o.seed) {
                w.seed = static_cast<int>(*o.seed);
            }
            look.weathering = w;
        }
        if (!o.bevel.empty()) {
            look.bevel = bevel;
        }
        look.weightedNormals = weighted.value_or(look.weightedNormals);
        look.tilingBreakup = breakup.value_or(look.tilingBreakup);
        Answer failed;
        if (!runCommand(command, document, std::make_unique<SetLookSettingsCommand>(look), failed)) {
            return failed;
        }
        return success(command, lookAnswer(document.project().settings.look));
    });
}

}

std::vector<CommandSpec> lookCommands() {
    CommandSpec show;
    show.words = {"look", "show"};
    show.description = "Show the project's look settings: weathering, bevel width, weighted normals and tiling breakup.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return lookShow(context, *options); };
    };

    CommandSpec set;
    set.words = {"look", "set"};
    set.description = "Change how the build is finished: dirt and wear painted into vertex colours, the bevel width on "
                      "hard edges, weighted normals and tiling breakup in the engine materials. Everything is off by "
                      "default. What is left out stays. Weathering, bevel and weighted normals take effect at the next "
                      "build, tiling breakup at the next export.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--weathering", options->weathering,
                       "Dirt at the foot of outside walls, streaks under sills and openings and wear on outside corners, "
                       "painted into the vertex colour layer Plynth_Weathering. An amount from 0.05 to 1, or none to "
                       "turn it off.")
            ->type_name("amount|none");
        sub.add_option("--dirt-height", options->dirtHeight,
                       "Metres of dirt up from the foot of outside walls, 0 to 3. Turns weathering on when it is off.")
            ->type_name("metres");
        sub.add_option("--streaks", options->streaks, "Streaks under sills and openings. Turns weathering on when it is off.")
            ->type_name("on|off");
        sub.add_option("--edge-wear", options->edgeWear, "Wear on outside corners. Turns weathering on when it is off.")
            ->type_name("on|off");
        sub.add_option("--seed", options->seed,
                       "Seed of the weathering pattern, 0 to 2147483647; the same seed gives the same pattern. Turns "
                       "weathering on when it is off.")
            ->type_name("number");
        sub.add_option("--bevel", options->bevel,
                       "Bevel width on wall corners, slab edges, sills and frames in metres, 0.002 to 0.05, or none for "
                       "the build's own bevel.")
            ->type_name("metres|none");
        sub.add_option("--weighted-normals", options->weightedNormals,
                       "Weighted normals on hard edges, so flat faces stay flat and bevels catch the light.")
            ->type_name("on|off");
        sub.add_option("--tiling-breakup", options->tilingBreakup,
                       "Macro colour variation and a detail normal in the engine materials of large tiled surfaces, "
                       "driven by world position, so repeats do not show.")
            ->type_name("on|off");
        return [options](const RunContext& context) { return lookSet(context, *options); };
    };

    return {show, set};
}

}
