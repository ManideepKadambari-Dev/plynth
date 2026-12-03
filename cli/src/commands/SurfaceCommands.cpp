#include "../Common.h"

#include <plynth/core/PartSlots.h>
#include <plynth/core/SurfaceUvs.h>
#include <plynth/core/catalog/MaterialInfo.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct ListOptions {
    std::string project;
    std::string kind;
};

struct UvSetOptions {
    std::string project;
    std::string slot;
    std::optional<std::string> offset;
    std::optional<double> rotation;
    std::optional<double> tileSize;
    bool reset = false;
};

// One texture placement as an answer entry.
Json placementJson(const SurfaceUv& uv) {
    Json entry = Json::object();
    entry["slot"] = uv.slot;
    entry["offset"] = Json::array({uv.offsetU, uv.offsetV});
    entry["rotation"] = uv.rotation;
    entry["tile_size"] = uv.tileSize ? Json(*uv.tileSize) : Json(nullptr);
    return entry;
}

// The placement of a slot as an answer value, or null.
Json placementOrNull(const Plan& plan, const std::string& slot) {
    const SurfaceUv* uv = findSurfaceUv(plan, slot);
    return uv ? placementJson(*uv) : Json(nullptr);
}

// Lists the surfaces a build of the project can place textures on, with their placements.
Answer surfaceList(const RunContext& context, const ListOptions& options) {
    const std::string command = "surface list";
    std::optional<PartKind> kind;
    if (!options.kind.empty()) {
        kind = partKindFromName(options.kind);
        if (!kind) {
            return failure(command, fail(ErrorCode::InvalidValue,
                                         "The kind '" + options.kind + "' is unknown. Use wall_face, wall_top, threshold, fill, "
                                                                       "room_floor, room_ceiling, slab, stair, railing, roof, trim or build_part."));
        }
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.project().plan;
    Json list = Json::array();
    for (const PartSlot& slot : buildPartSlots(plan, folder)) {
        if (kind && slot.kind != *kind) {
            continue;
        }
        Json entry = Json::object();
        entry["slot"] = slot.name;
        entry["kind"] = std::string(partKindName(slot.kind));
        entry["object"] = slot.object;
        entry["floor"] = slot.floor;
        entry["part"] = slot.planId;
        entry["label"] = slot.label;
        entry["placement"] = placementOrNull(plan, slot.name);
        list.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["count"] = list.size();
    result["surfaces"] = std::move(list);
    return success(command, std::move(result));
}

// Lists the texture placements of the plan.
Answer surfaceUvList(const RunContext& context, const ListOptions& options) {
    const std::string command = "surface uv list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    Json list = Json::array();
    for (const SurfaceUv& uv : document.project().plan.surfaceUvs) {
        list.push_back(placementJson(uv));
    }
    Json result = Json::object();
    result["count"] = list.size();
    result["surface_uvs"] = std::move(list);
    return success(command, std::move(result));
}

// Sets or resets the texture placement of one surface. Values left out keep the surface's own.
Answer surfaceUvSet(const RunContext& context, const UvSetOptions& options) {
    const std::string command = "surface uv set";
    if (!options.reset && !options.offset && !options.rotation && !options.tileSize) {
        return badArguments(command, "bad_arguments", "Give --offset, --rotation, --tile-size or --reset.");
    }
    if (options.reset && (options.offset || options.rotation || options.tileSize)) {
        return badArguments(command, "bad_arguments", "Give --reset alone, or the values to change.");
    }
    std::optional<std::array<double, 2>> offset;
    if (options.offset) {
        std::array<double, 2> parsed{0.0, 0.0};
        if (const Status s = parseUvOffset(*options.offset, parsed); !s.ok()) {
            return failure(command, s);
        }
        offset = parsed;
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    return editProject(command, context, options.project, [&](Document& document) {
        std::optional<SurfaceUv> placement;
        if (!options.reset) {
            const SurfaceUv* now = findSurfaceUv(document.project().plan, options.slot);
            SurfaceUv wanted = now ? *now : SurfaceUv{};
            wanted.slot = options.slot;
            if (offset) {
                wanted.offsetU = (*offset)[0];
                wanted.offsetV = (*offset)[1];
            }
            if (options.rotation) {
                wanted.rotation = *options.rotation;
            }
            if (options.tileSize) {
                wanted.tileSize = *options.tileSize == 0.0 ? std::nullopt : options.tileSize;
            }
            placement = wanted;
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetSurfaceUvCommand>(options.slot, placement), refused)) {
            return refused;
        }
        bool known = false;
        for (const PartSlot& slot : buildPartSlots(document.project().plan, folder)) {
            if (slot.name == options.slot) {
                known = true;
                break;
            }
        }
        Json result = Json::object();
        result["slot"] = options.slot;
        result["placement"] = placementOrNull(document.project().plan, options.slot);
        result["known"] = known;
        return success(command, std::move(result));
    });
}

}

std::vector<CommandSpec> surfaceCommands() {
    CommandSpec list;
    list.words = {"surface", "list"};
    list.description = "List the surfaces textures can be placed on: wall sides, room floors and ceilings, roof planes and "
                       "the other part slots, with their texture placement. Slots that depend on materials appear "
                       "after the first build.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--kind", options->kind,
                       "Only this kind: wall_face, wall_top, threshold, fill, room_floor, room_ceiling, slab, stair, "
                       "railing, roof, trim or build_part.")
            ->type_name("kind");
        return [options](const RunContext& context) { return surfaceList(context, *options); };
    };

    CommandSpec uvList;
    uvList.words = {"surface", "uv", "list"};
    uvList.description = "List the texture placements of single surfaces.";
    uvList.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return surfaceUvList(context, *options); };
    };

    CommandSpec uvSet;
    uvSet.words = {"surface", "uv", "set"};
    uvSet.description = "Move, turn or rescale the texture on one surface, named by its part slot such as Wall_w3_Left "
                        "or Floor_r2 (see surface list). Applied after the material's own placement. Values left out "
                        "stay as they are.";
    uvSet.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<UvSetOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("slot", options->slot, "The part slot of the surface, such as Wall_w3_Left.")->type_name("slot")->required();
        sub.add_option("--offset", options->offset, "Move the texture by these metres along U and V, such as 0.25,-0.5 (write --offset=-0.25,0.5 when it starts "
                       "with a minus).")
            ->type_name("u,v");
        sub.add_option("--rotation", options->rotation, "Turn the texture counter clockwise, -360 to 360 degrees.")
            ->type_name("degrees");
        sub.add_option("--tile-size", options->tileSize,
                       "Metres per repeat along U on this surface, 0.01 to 100. 0 gives back the material's.")
            ->type_name("metres");
        sub.add_flag("--reset", options->reset, "Take the surface's own placement off.");
        return [options](const RunContext& context) { return surfaceUvSet(context, *options); };
    };

    return {list, uvList, uvSet};
}

}
