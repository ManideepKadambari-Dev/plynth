#include "../Registry.h"

#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/EaveLift.h>
#include <plynth/core/Rafters.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/RoofEaveCommands.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

// The roof covering and cone roof options. None yet.
std::vector<CommandSpec> roofCoveringCommands() {
    return {};
}

namespace {

struct EaveOptions {
    std::string project;
    std::string target;
    std::optional<double> lift;
    std::optional<double> curve;
};

struct RafterOptions {
    std::string project;
    std::string library;
    std::string target;
    std::optional<double> spacing;
    std::optional<double> width;
    std::optional<double> depth;
    std::optional<double> tail;
    std::string material; // an id, or none
    std::string asset;    // an id, or none
    bool off = false;
};

// The roof id core uses for a target: "roof" for default, otherwise the id given.
std::string roofIdOf(const std::string& target) {
    return target == "default" ? std::string(kRoofDefaultPartId) : target;
}

// The eave lift of a roof as an answer.
Json eaveJson(const std::string& target, const RoofSettings& settings) {
    Json out = Json::object();
    out["roof"] = target;
    out["type"] = settings.type;
    out["eave_lift"] = settings.eaveLift;
    out["eave_curve"] = settings.eaveCurve;
    const RoofType* type = findRoofType(settings.type);
    out["lifted"] = type != nullptr && type->usesEaveLift() && settings.eaveLift > 0.0;
    return out;
}

// The rafters of a roof as an answer: null when it has none.
Json raftersJson(const std::string& target, const RoofSettings& settings) {
    Json out = Json::object();
    out["roof"] = target;
    if (!settings.rafters) {
        out["rafters"] = nullptr;
        return out;
    }
    const ExposedRafters& r = *settings.rafters;
    Json entry = Json::object();
    entry["spacing"] = r.spacing;
    entry["width"] = r.width;
    entry["depth"] = r.depth;
    entry["tail"] = r.tail;
    entry["material"] = r.material ? Json(*r.material) : Json(nullptr);
    entry["asset"] = partAssetJson(r.asset);
    out["rafters"] = std::move(entry);
    return out;
}

// Sets the eave lift and curve of the roof default or a roof section entry.
Answer roofEaves(const RunContext& context, const EaveOptions& options) {
    const std::string command = "roof eaves";
    if (!options.lift && !options.curve) {
        return badArguments(command, "bad_arguments", "Give --lift, --curve or both.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const std::string id = roofIdOf(options.target);
        const bool known = id == kRoofDefaultPartId || findRoofSection(document.plan(), id) != nullptr;
        const RoofSettings* current = known ? roofSettingsOf(document.plan(), id) : nullptr;
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no roof section entry " + options.target +
                                                                  ". Name default or a roof section id such as rf1."));
        }
        const double lift = options.lift.value_or(current->eaveLift);
        const double curve = options.curve.value_or(current->eaveCurve);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetEaveLiftCommand>(id, lift, curve), refused)) {
            return refused;
        }
        return success(command, eaveJson(options.target, *roofSettingsOf(document.plan(), id)));
    });
}

// Checks a rafter material id against the library. Nothing to check for none or empty.
bool checkRafterMaterial(const std::string& command, const RunContext& context, const RafterOptions& options,
                         Answer& failed) {
    if (options.material.empty() || options.material == "none") {
        return true;
    }
    if (!checkIdArgument(command, options.material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, options.library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, options.material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Gives a roof default, roof section or canopy exposed rafters, changes them, or takes them away with --off.
Answer roofRafters(const RunContext& context, const RafterOptions& options) {
    const std::string command = "roof rafters";
    const bool anyValue = options.spacing || options.width || options.depth || options.tail ||
                          !options.material.empty() || !options.asset.empty();
    if (options.off && anyValue) {
        return badArguments(command, "bad_arguments", "--off takes no other value.");
    }
    Answer failed;
    PartAssetChoice asset;
    if (!checkRafterMaterial(command, context, options, failed) ||
        !choosePartAsset(command, context, options.library, "--asset", options.asset, asset, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const std::string id = roofIdOf(options.target);
        const RoofSettings* current = roofSettingsOf(document.plan(), id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no roof section entry or canopy " +
                                                                  options.target +
                                                                  ". Name default, a roof section id or a canopy id."));
        }
        std::optional<ExposedRafters> values;
        if (!options.off) {
            values = current->rafters.value_or(ExposedRafters{});
            if (options.spacing) values->spacing = *options.spacing;
            if (options.width) values->width = *options.width;
            if (options.depth) values->depth = *options.depth;
            if (options.tail) values->tail = *options.tail;
            if (options.material == "none") {
                values->material.reset();
            } else if (!options.material.empty()) {
                values->material = options.material;
            }
            putPartAsset(values->asset, asset);
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetExposedRaftersCommand>(id, values, false), refused)) {
            return refused;
        }
        return success(command, raftersJson(options.target, *roofSettingsOf(document.plan(), id)));
    });
}

}

// The eave lift and exposed rafter commands.
std::vector<CommandSpec> roofEaveCommands() {
    CommandSpec eaves;
    eaves.words = {"roof", "eaves"};
    eaves.description = "Lift the eaves of the roof default (roof eaves default) or a roof section entry at the "
                        "corners, sweeping up as on Chinese and Japanese roofs. Gable, hip and dutch gable roofs only.";
    eaves.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<EaveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("target", options->target, "default, or a roof section id such as rf1.")
            ->type_name("id")
            ->required();
        sub.add_option("--lift", options->lift, "How far the eaves rise at the corners, 0 to 1.5 metres. 0 turns it off.")
            ->type_name("metres");
        sub.add_option("--curve", options->curve,
                       "How much of each eave edge the lift curves over, 0.1 to 0.5 of its length.")
            ->type_name("share");
        return [options](const RunContext& context) { return roofEaves(context, *options); };
    };

    CommandSpec rafters;
    rafters.words = {"roof", "rafters"};
    rafters.description = "Show rafter ends under the overhang of the roof default (roof rafters default), a roof "
                          "section entry or a canopy, change them, or take them away with --off.";
    rafters.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RafterOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("target", options->target, "default, a roof section id such as rf1, or a canopy id.")
            ->type_name("id")
            ->required();
        sub.add_option("--spacing", options->spacing, "Rafter centre to centre, 0.2 to 3 metres. Default 0.6.")
            ->type_name("metres");
        sub.add_option("--width", options->width, "Rafter width, 0.02 to 0.5 metres, less than the spacing. Default 0.075.")
            ->type_name("metres");
        sub.add_option("--depth", options->depth, "Rafter depth, 0.02 to 1 metre. Default 0.2.")->type_name("metres");
        sub.add_option("--tail", options->tail, "How far rafters reach past the eaves, 0 to 1 metre. Default 0.")
            ->type_name("metres");
        sub.add_option("--material", options->material, "Material id for the rafters, or none for the deck default.")
            ->type_name("id|none");
        addPartAssetOption(sub, "--asset", options->asset, "each rafter, tilted with the roof");
        sub.add_flag("--off", options->off, "Take the rafters away.");
        return [options](const RunContext& context) { return roofRafters(context, *options); };
    };
    return {eaves, rafters};
}

}
