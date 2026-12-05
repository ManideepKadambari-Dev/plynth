#include "../CatalogCommon.h"
#include "../Common.h"
#include "../Registry.h"

#include <plynth/core/RoofCoverings.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/RoofCommands.h>
#include <plynth/core/commands/RoofCoveringCommands.h>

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

// The eave lift and exposed rafter options. None yet.
std::vector<CommandSpec> roofEaveCommands() {
    return {};
}

}
