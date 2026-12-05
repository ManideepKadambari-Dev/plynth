#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"
#include "../Registry.h"

#include <plynth/core/EaveLift.h>
#include <plynth/core/Rafters.h>
#include <plynth/core/RoofCoverings.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/RoofCommands.h>
#include <plynth/core/commands/RoofCoveringCommands.h>
#include <plynth/core/commands/RoofEaveCommands.h>

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

// What roof covering is given.
struct CoveringOptions {
    std::string project;
    std::string library;
    std::string target; // default, a roof section id, or empty with --floor and --at
    std::string floor;
    std::string at;
    std::string type;   // a covering id, or none
    std::optional<double> thickness;
    std::optional<double> rounding;
    std::string material; // an id, or none
};

// A covering in answers: type, thickness, rounding and material, or null for none.
Json coveringJson(const std::optional<RoofCovering>& covering) {
    if (!covering) {
        return Json(nullptr);
    }
    Json json = Json::object();
    json["type"] = covering->type;
    json["thickness"] = covering->thickness;
    json["rounding"] = covering->rounding;
    json["material"] = covering->material ? Json(*covering->material) : Json(nullptr);
    return json;
}

// The answer of roof covering: what it changed and the covering it has now.
Json coveringAnswer(const std::string& target, const std::optional<RoofCovering>& covering) {
    Json result = Json::object();
    result["target"] = target;
    result["covering"] = coveringJson(covering);
    return result;
}

// Reads x,y of --at into a point. False when the text is not two numbers.
bool coveringPoint(const std::string& text, double& x, double& y) {
    const auto comma = text.find(',');
    if (comma == std::string::npos) {
        return false;
    }
    const std::string first = text.substr(0, comma);
    const std::string second = text.substr(comma + 1);
    char* end = nullptr;
    x = std::strtod(first.c_str(), &end);
    if (first.empty() || *end != '\0') {
        return false;
    }
    y = std::strtod(second.c_str(), &end);
    return !second.empty() && *end == '\0';
}

// Checks a covering material id against the library, as material set does. Not used for none.
bool checkCoveringMaterial(const std::string& command, const RunContext& context, const CoveringOptions& options,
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

// The covering the options leave: none for --type none, else the current one (or a new thatch) with the options
// given put on it.
std::optional<RoofCovering> coveringAfter(const CoveringOptions& options, const std::optional<RoofCovering>& current) {
    if (options.type == "none") {
        return std::nullopt;
    }
    RoofCovering covering = current.value_or(RoofCovering{});
    if (!options.type.empty()) {
        covering.type = options.type;
    }
    if (options.thickness) {
        covering.thickness = *options.thickness;
        if (!options.rounding && covering.rounding > covering.thickness) {
            covering.rounding = covering.thickness;
        }
    }
    if (options.rounding) {
        covering.rounding = *options.rounding;
    }
    if (options.material == "none") {
        covering.material.reset();
    } else if (!options.material.empty()) {
        covering.material = options.material;
    }
    return covering;
}

// Puts a covering on the roof default, one roof section entry, or the section at a point (which gets an entry with
// its settings when it has none), or takes it off with --type none.
Answer roofCovering(const RunContext& context, const CoveringOptions& options) {
    const std::string command = "roof covering";
    const bool isDefault = options.target == "default";
    const bool anyValue = !options.type.empty() || options.thickness || options.rounding || !options.material.empty();
    if (!anyValue) {
        return badArguments(command, "bad_arguments", "Give at least one of --type, --thickness, --rounding and --material.");
    }
    if (options.type == "none" && (options.thickness || options.rounding || !options.material.empty())) {
        return badArguments(command, "bad_arguments", "--type none takes no --thickness, --rounding or --material.");
    }
    if (isDefault && (!options.floor.empty() || !options.at.empty())) {
        return badArguments(command, "bad_arguments", "The roof default takes no --floor or --at.");
    }
    if (options.target.empty() && options.at.empty()) {
        return badArguments(command, "bad_arguments", "Name a roof section id, default, or give --floor and --at.");
    }
    if (!options.target.empty() && !options.at.empty()) {
        return badArguments(command, "bad_arguments", "Give a roof section id or --at, not both.");
    }
    double atX = 0.0;
    double atY = 0.0;
    if (!options.at.empty() && !coveringPoint(options.at, atX, atY)) {
        return badArguments(command, "bad_arguments", "--at is x,y in metres.");
    }
    Answer refused;
    if (!checkCoveringMaterial(command, context, options, refused)) {
        return refused;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer failed;
        if (isDefault) {
            const std::optional<RoofCovering> covering = coveringAfter(options, document.plan().roof.covering);
            if (!runCommand(command, document, std::make_unique<SetRoofCoveringCommand>("default", covering), failed)) {
                return failed;
            }
            return success(command, coveringAnswer("default", document.plan().roof.covering));
        }

        Id entryId = options.target;
        if (entryId.empty()) {
            const Floor* floor = resolveFloor(command, document.plan(), options.floor, failed);
            if (floor == nullptr) {
                return failed;
            }
            const std::optional<RoofArea> area = roofAreaAt(document.plan(), floor->id, Vec2{atX, atY});
            if (!area) {
                return failure(command, fail(ErrorCode::InvalidValue, "There is no roof section there."));
            }
            if (area->section.empty()) {
                RoofSettings settings = area->settings;
                settings.covering = coveringAfter(options, settings.covering);
                if (settings.covering) {
                    if (const Status s = checkRoofCoveringChoice(*settings.covering); !s.ok()) {
                        return failure(command, s);
                    }
                }
                auto add = std::make_unique<AddRoofSectionCommand>(floor->id, atX, atY, settings);
                const AddRoofSectionCommand* raw = add.get();
                if (!runCommand(command, document, std::move(add), failed)) {
                    return failed;
                }
                const RoofSection* added = findRoofSection(document.plan(), raw->newSectionId());
                return success(command, coveringAnswer(raw->newSectionId(),
                                                       added ? added->settings.covering : std::nullopt));
            }
            entryId = area->section;
        }

        const RoofSection* current = findRoofSection(document.plan(), entryId);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no roof section " + entryId + "."));
        }
        const std::optional<RoofCovering> covering = coveringAfter(options, current->settings.covering);
        if (!runCommand(command, document, std::make_unique<SetRoofCoveringCommand>(entryId, covering), failed)) {
            return failed;
        }
        const RoofSection* changed = findRoofSection(document.plan(), entryId);
        return success(command, coveringAnswer(entryId, changed ? changed->settings.covering : std::nullopt));
    });
}

// Lists the roof coverings.
Answer roofCoverings() {
    Json coverings = Json::array();
    for (const RoofCoveringType* type : allRoofCoveringTypes()) {
        Json item = Json::object();
        item["id"] = std::string(type->id());
        item["name"] = std::string(type->name());
        coverings.push_back(std::move(item));
    }
    Json result = Json::object();
    result["coverings"] = std::move(coverings);
    return success("roof coverings", std::move(result));
}

}

// The roof covering commands: roof covering puts a covering such as thatch on a roof or takes it off, and roof
// coverings lists them. The cone roof needs no command of its own: roof set --type cone.
std::vector<CommandSpec> roofCoveringCommands() {
    CommandSpec set;
    set.words = {"roof", "covering"};
    set.description = "Put a covering such as thatch on the roof default (roof covering default), a roof section entry "
                      "(roof covering rf1) or the section at a point (--floor and --at, added when it has no entry), or "
                      "take it off with --type none. The covering replaces the roof's plain covering and fascia.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CoveringOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("target", options->target, "default, or a roof section id such as rf1.")->type_name("id");
        sub.add_option("--floor", options->floor, "Floor of the section for --at. Default: the first floor.")
            ->type_name("id");
        sub.add_option("--at", options->at, "A point x,y in metres inside the section.")->type_name("x,y");
        sub.add_option("--type", options->type, "Covering type, or none to take it off. See roof coverings.")
            ->type_name("id|none");
        sub.add_option("--thickness", options->thickness, "How thick the covering is, 0.05 to 1 metre.")
            ->type_name("metres");
        sub.add_option("--rounding", options->rounding,
                       "Radius of the rounded eaves, verges and ridge, from 0 up to the thickness, metres.")
            ->type_name("metres");
        sub.add_option("--material", options->material, "Material id for the covering, or none.")->type_name("id");
        return [options](const RunContext& context) { return roofCovering(context, *options); };
    };
    CommandSpec list;
    list.words = {"roof", "coverings"};
    list.description = "List the roof coverings.";
    list.setup = [](CLI::App&) -> Handler {
        return [](const RunContext&) { return roofCoverings(); };
    };
    return {set, list};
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
