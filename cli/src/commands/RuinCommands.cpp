#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/PartAssets.h>
#include <plynth/core/Ruins.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/commands/RuinCommands.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct ShowOptions {
    std::string project;
};

struct SetOptions {
    std::string project;
    std::string library;
    std::optional<int> seed;
    std::optional<double> amount;
    std::string roofs;
    std::string glass;
    std::string rubble;
    std::string rubbleAsset; // a catalog asset id, or none
};

// The answer form of a part asset: its id, size and look.
Json partAssetJson(const std::optional<PartAsset>& asset) {
    if (!asset) {
        return Json(nullptr);
    }
    Json json = Json::object();
    json["id"] = asset->id;
    Json size = Json::object();
    size["width"] = asset->size.width;
    size["depth"] = asset->size.depth;
    size["height"] = asset->size.height;
    json["size"] = std::move(size);
    Json materials = Json::array();
    for (const ItemMaterial& m : asset->materials) {
        Json entry = Json::object();
        entry["slot"] = m.slot;
        entry["material"] = m.material;
        materials.push_back(std::move(entry));
    }
    json["materials"] = std::move(materials);
    json["hidden_parts"] = asset->hiddenParts;
    return json;
}

// The answer form of the plan's ruin, or null without one.
Json ruinJson(const std::optional<Ruin>& ruin) {
    if (!ruin) {
        return Json(nullptr);
    }
    Json json = Json::object();
    json["seed"] = ruin->seed;
    json["amount"] = ruin->amount;
    json["roofs"] = ruin->roofs;
    json["glass"] = ruin->glass;
    json["rubble"] = ruin->rubble;
    json["rubble_asset"] = partAssetJson(ruin->rubbleAsset);
    return json;
}

// What the ruin takes from each floor, worked out as the build does: the counts of breaks, roof holes, slab holes and
// rubble heaps, and the openings that lose their door or window. Empty without a ruin.
Json ruinFloorsJson(const Project& project) {
    Json floors = Json::array();
    if (!project.plan.ruin) {
        return floors;
    }
    const std::vector<double> levels = floorElevations(project.plan);
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        const RuinFloor ruin = ruinFloor(project, i, levels);
        Json entry = Json::object();
        entry["floor"] = project.plan.floors[i].id;
        entry["wall_breaks"] = ruin.breaks.size();
        entry["roof_holes"] = ruin.roofCuts.size();
        entry["slab_holes"] = ruin.slabHoles.size();
        entry["rubble_heaps"] = ruin.heaps.size();
        entry["ruined_openings"] = ruin.ruinedOpenings;
        floors.push_back(std::move(entry));
    }
    return floors;
}

// The answer of the ruin commands: the ruin and what it takes from each floor.
Json ruinAnswer(const Project& project) {
    Json result = Json::object();
    result["ruin"] = ruinJson(project.plan.ruin);
    result["floors"] = ruinFloorsJson(project);
    return result;
}

// Reads an on or off value. Empty when the option was not given.
std::optional<bool> onOff(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
    return text == "on";
}

// Makes the rubble asset for the --rubble-asset value from the library, before anything is opened for writing.
// chosen stays empty for none. False with failed filled for an unknown, broken or unmeasured asset.
bool chooseRubbleAsset(const std::string& command, const RunContext& context, const SetOptions& options,
                       std::optional<PartAsset>& chosen, Answer& failed) {
    if (options.rubbleAsset == "none") {
        return true;
    }
    if (!checkIdArgument(command, options.rubbleAsset, failed)) {
        return false;
    }
    OpenedCatalog opened;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    const std::optional<AssetRecord> record = opened.catalog->asset(options.rubbleAsset);
    if (!record) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no asset " + options.rubbleAsset + " in the library."));
        return false;
    }
    if (record->state == AssetState::Broken) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "The asset " + options.rubbleAsset + " is broken: " + record->problem));
        return false;
    }
    const AssetInfoRead read = readAssetInfo(record->folder / "info.json", record->id);
    if (!read.status.ok()) {
        failed = failure(command, read.status);
        return false;
    }
    chosen = partAssetFor(read.info);
    if (!chosen) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "The asset " + options.rubbleAsset + " has no size yet. Measure it in Blender first."));
        return false;
    }
    return true;
}

// Shows the plan's ruin and what it takes from each floor.
Answer ruinShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "ruin show";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    return success(command, ruinAnswer(document.project()));
}

// Builds the plan as a ruin, or changes its ruin. What is left out stays, or takes the default for a new ruin.
Answer ruinSet(const RunContext& context, const SetOptions& options) {
    const std::string command = "ruin set";
    std::optional<PartAsset> chosen;
    Answer failed;
    if (!options.rubbleAsset.empty() && !chooseRubbleAsset(command, context, options, chosen, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Ruin ruin = document.plan().ruin.value_or(Ruin{});
        if (options.seed) {
            ruin.seed = *options.seed;
        }
        if (options.amount) {
            ruin.amount = *options.amount;
        }
        ruin.roofs = onOff(options.roofs).value_or(ruin.roofs);
        ruin.glass = onOff(options.glass).value_or(ruin.glass);
        ruin.rubble = onOff(options.rubble).value_or(ruin.rubble);
        if (!options.rubbleAsset.empty()) {
            // The same asset again keeps its look; another one starts with none.
            if (!chosen || !ruin.rubbleAsset || ruin.rubbleAsset->id != chosen->id) {
                ruin.rubbleAsset = chosen;
            }
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetRuinCommand>(ruin), refused)) {
            return refused;
        }
        return success(command, ruinAnswer(document.project()));
    });
}

// Builds the plan whole again. The ruin's settings are not kept.
Answer ruinClear(const RunContext& context, const ShowOptions& options) {
    const std::string command = "ruin clear";
    return editProject(command, context, options.project, [&](Document& document) {
        if (!document.plan().ruin) {
            return success(command, ruinAnswer(document.project()));
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetRuinCommand>(std::nullopt), refused)) {
            return refused;
        }
        return success(command, ruinAnswer(document.project()));
    });
}

}

std::vector<CommandSpec> ruinCommands() {
    CommandSpec show;
    show.words = {"ruin", "show"};
    show.description = "Show the ruin setting and what it breaks on each floor: wall breaks, roof and slab holes, "
                       "rubble heaps and the openings that lose their door or window.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return ruinShow(context, *options); };
    };

    CommandSpec set;
    set.words = {"ruin", "set"};
    set.description = "Build a ruined version of the building, the same each time for the same seed, or change it. "
                      "Values left out stay as they are.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("--seed", options->seed, "The seed, a whole number. Another seed breaks it another way. Default: 1.")
            ->type_name("number");
        sub.add_option("--amount", options->amount, "How ruined, from 0.05 (a few breaks) to 1 (a shell). Default: 0.5.")
            ->type_name("number");
        sub.add_option("--roofs", options->roofs, "Whether roofs and slabs break too, and wall tops under a roof. Default: on.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--glass", options->glass, "Whether glass and doors are left out. Default: on.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--rubble", options->rubble, "Whether heaps of rubble lie at the foot of the breaks. Default: on.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_option("--rubble-asset", options->rubbleAsset,
                       "A catalog asset to place at every rubble heap instead of Plynth's heaps, or none for Plynth's "
                       "again. Its look is set with part look ruin rubble.")
            ->type_name("id|none");
        return [options](const RunContext& context) { return ruinSet(context, *options); };
    };

    CommandSpec clear;
    clear.words = {"ruin", "clear"};
    clear.description = "Build the building whole again.";
    clear.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return ruinClear(context, *options); };
    };

    return {show, set, clear};
}

}
