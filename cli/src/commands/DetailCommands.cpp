#include "../CatalogCommon.h"
#include "../Common.h"
#include "../PartAssetCommon.h"

#include <plynth/core/ArchDetails.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/commands/DetailCommands.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth::cli {

namespace {

constexpr std::string_view kDetailRoles[] = {kSkirtingRole, kCorniceRole, kCasingRole, kSillRole, kCopingRole,
                                             kSlabEdgeRole};

struct ShowOptions {
    std::string project;
};

struct SetOptions {
    std::string project;
    std::string library;
    std::string coping;
    std::optional<double> copingThickness;
    std::optional<double> copingOverhang;
    std::string copingMaterial;
    std::string slabEdge;
    std::string slabEdgeProfile;
    std::optional<double> slabEdgeHeight;
    std::optional<double> slabEdgeDepth;
    std::string slabEdgeMaterial;
};

struct RoomTypeOptions {
    std::string project;
    std::string roomType;
    std::string skirting;
    std::string cornice;
};

// Reads on, off or default. Empty when the text is none of them; default gives a set but empty value.
std::optional<std::optional<bool>> readSwitch(const std::string& text)
{
    if (text == "on") return std::optional<std::optional<bool>>(std::in_place, true);
    if (text == "off") return std::optional<std::optional<bool>>(std::in_place, false);
    if (text == "default") return std::optional<std::optional<bool>>(std::in_place, std::nullopt);
    return std::nullopt;
}

// The details answer: copings, slab edges, the asset of each role, the room type rules and the built-in room
// types without skirting or cornices.
Json detailsJson(const PlanDetails& d) {
    Json result = Json::object();
    Json coping = Json::object();
    coping["enabled"] = d.coping.enabled;
    coping["thickness"] = d.coping.thickness;
    coping["overhang"] = d.coping.overhang;
    coping["material"] = d.coping.material ? Json(*d.coping.material) : Json(nullptr);
    result["coping"] = std::move(coping);
    Json edge = Json::object();
    edge["enabled"] = d.slabEdge.enabled;
    edge["profile"] = d.slabEdge.profile;
    edge["profile_found"] = findTrimProfile(d.slabEdge.profile) != nullptr;
    edge["height"] = d.slabEdge.height;
    edge["depth"] = d.slabEdge.depth;
    edge["material"] = d.slabEdge.material ? Json(*d.slabEdge.material) : Json(nullptr);
    result["slab_edge"] = std::move(edge);
    Json assets = Json::object();
    for (std::string_view role : kDetailRoles) {
        const std::optional<PartAsset>* field = detailAssetField(d, role);
        assets[std::string(role)] = partAssetJson(field ? *field : std::optional<PartAsset>{});
    }
    result["part"] = std::string(kDetailsPartId);
    result["assets"] = std::move(assets);
    Json rooms = Json::array();
    for (const RoomType& type : roomTypes()) {
        const std::optional<std::string> id = type.id;
        Json entry = Json::object();
        entry["room_type"] = type.id;
        entry["skirting"] = roomGetsTrim(d, id, TrimKind::Skirting);
        entry["cornice"] = roomGetsTrim(d, id, TrimKind::Cornice);
        const RoomTypeTrim* own = findRoomTypeTrim(d, type.id);
        entry["own"] = own != nullptr;
        rooms.push_back(std::move(entry));
    }
    for (const RoomTypeTrim& own : d.roomTypes) {
        if (findRoomType(own.roomType)) continue;
        const std::optional<std::string> id = own.roomType;
        Json entry = Json::object();
        entry["room_type"] = own.roomType;
        entry["skirting"] = roomGetsTrim(d, id, TrimKind::Skirting);
        entry["cornice"] = roomGetsTrim(d, id, TrimKind::Cornice);
        entry["own"] = true;
        rooms.push_back(std::move(entry));
    }
    result["room_types"] = std::move(rooms);
    return result;
}

// Shows the architectural details of the project.
Answer detailsShow(const RunContext& context, const ShowOptions& options) {
    const std::string command = "details show";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    return success(command, detailsJson(document.plan().details));
}

// Changes the copings and slab edges. What is left out stays.
Answer detailsSet(const RunContext& context, const SetOptions& options) {
    const std::string command = "details set";
    const bool any = !options.coping.empty() || options.copingThickness || options.copingOverhang ||
                     !options.copingMaterial.empty() || !options.slabEdge.empty() || !options.slabEdgeProfile.empty() ||
                     options.slabEdgeHeight || options.slabEdgeDepth || !options.slabEdgeMaterial.empty();
    if (!any) {
        return badArguments(command, "bad_arguments", "Give at least one --coping or --slab-edge option.");
    }
    for (const std::string* value : {&options.coping, &options.slabEdge}) {
        if (!value->empty() && *value != "on" && *value != "off") {
            return badArguments(command, "bad_arguments", "--coping and --slab-edge take on or off.");
        }
    }
    Answer failed;
    if (!registerShapesFor(command, context, options.library, failed)) {
        return failed;
    }
    if (!options.slabEdgeProfile.empty() && findTrimProfile(options.slabEdgeProfile) == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no trim profile " + options.slabEdgeProfile +
                                                              ". Run 'plynth trim profiles' to list them."));
    }
    return editProject(command, context, options.project, [&](Document& document) {
        PlanDetails details = document.plan().details;
        if (!options.coping.empty()) details.coping.enabled = options.coping == "on";
        details.coping.thickness = options.copingThickness.value_or(details.coping.thickness);
        details.coping.overhang = options.copingOverhang.value_or(details.coping.overhang);
        if (!options.copingMaterial.empty()) {
            details.coping.material = options.copingMaterial == "none" ? std::nullopt
                                                                        : std::optional<std::string>(options.copingMaterial);
        }
        if (!options.slabEdge.empty()) details.slabEdge.enabled = options.slabEdge == "on";
        if (!options.slabEdgeProfile.empty()) details.slabEdge.profile = options.slabEdgeProfile;
        details.slabEdge.height = options.slabEdgeHeight.value_or(details.slabEdge.height);
        details.slabEdge.depth = options.slabEdgeDepth.value_or(details.slabEdge.depth);
        if (!options.slabEdgeMaterial.empty()) {
            details.slabEdge.material = options.slabEdgeMaterial == "none"
                                            ? std::nullopt
                                            : std::optional<std::string>(options.slabEdgeMaterial);
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetPlanDetailsCommand>(details), refused)) {
            return refused;
        }
        return success(command, detailsJson(document.plan().details));
    });
}

// Sets whether rooms of one type get skirting and cornices.
Answer detailsRoomType(const RunContext& context, const RoomTypeOptions& options) {
    const std::string command = "details room-type";
    if (options.skirting.empty() && options.cornice.empty()) {
        return badArguments(command, "bad_arguments", "Give --skirting or --cornice, each on, off or default.");
    }
    const std::optional<std::optional<bool>> skirting =
        options.skirting.empty() ? std::optional<std::optional<bool>>() : readSwitch(options.skirting);
    const std::optional<std::optional<bool>> cornice =
        options.cornice.empty() ? std::optional<std::optional<bool>>() : readSwitch(options.cornice);
    if ((!options.skirting.empty() && !skirting) || (!options.cornice.empty() && !cornice)) {
        return badArguments(command, "bad_arguments", "--skirting and --cornice take on, off or default.");
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const RoomTypeTrim* own = findRoomTypeTrim(document.plan().details, options.roomType);
        const std::optional<bool> keptSkirting = own ? own->skirting : std::nullopt;
        const std::optional<bool> keptCornice = own ? own->cornice : std::nullopt;
        Answer refused;
        if (!runCommand(command, document,
                        std::make_unique<SetRoomTypeTrimCommand>(options.roomType, skirting ? *skirting : keptSkirting,
                                                                 cornice ? *cornice : keptCornice),
                        refused)) {
            return refused;
        }
        return success(command, detailsJson(document.plan().details));
    });
}

}

std::vector<CommandSpec> detailCommands() {
    CommandSpec show;
    show.words = {"details", "show"};
    show.description = "Show the architectural details: parapet copings, slab edge bands, the catalog asset on each "
                       "detail and which room types get skirting and cornices.";
    show.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ShowOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return detailsShow(context, *options); };
    };

    CommandSpec set;
    set.words = {"details", "set"};
    set.description = "Turn parapet copings and slab edge bands on or off, or change their size, profile or material.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--coping", options->coping, "Build copings on flat roof parapets.")->type_name("on|off");
        sub.add_option("--coping-thickness", options->copingThickness, "Coping thickness in metres, 0.02 to 0.3.")
            ->type_name("metres");
        sub.add_option("--coping-overhang", options->copingOverhang,
                       "How far the coping reaches past each face of the parapet, in metres, 0 to 0.3.")
            ->type_name("metres");
        sub.add_option("--coping-material", options->copingMaterial,
                       "Material id of the copings, or none for the outside wall material.")
            ->type_name("id|none");
        sub.add_option("--slab-edge", options->slabEdge, "Build a band over the slab edge at every floor line.")
            ->type_name("on|off");
        sub.add_option("--slab-edge-profile", options->slabEdgeProfile, "Trim profile id of the band. Default slab_edge.")
            ->type_name("id");
        sub.add_option("--slab-edge-height", options->slabEdgeHeight, "Band height in metres, 0.05 to 1.")
            ->type_name("metres");
        sub.add_option("--slab-edge-depth", options->slabEdgeDepth, "How far the band stands out, in metres, 0.005 to 0.3.")
            ->type_name("metres");
        sub.add_option("--slab-edge-material", options->slabEdgeMaterial,
                       "Material id of the band, or none for the outside wall material.")
            ->type_name("id|none");
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return detailsSet(context, *options); };
    };

    CommandSpec room;
    room.words = {"details", "room-type"};
    room.description = "Choose whether rooms of one type get skirting and cornices. Bathrooms, washrooms, toilets, "
                       "laundries, utility rooms, storage and garages have none unless set here.";
    room.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RoomTypeOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("type", options->roomType, "The room type id, for example bathroom.")->type_name("id")->required();
        sub.add_option("--skirting", options->skirting, "Skirting in these rooms.")->type_name("on|off|default");
        sub.add_option("--cornice", options->cornice, "Cornices in these rooms.")->type_name("on|off|default");
        return [options](const RunContext& context) { return detailsRoomType(context, *options); };
    };

    return {show, set, room};
}

}
