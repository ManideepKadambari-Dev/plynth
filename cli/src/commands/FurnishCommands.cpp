#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/Furnish.h>
#include <plynth/core/InteriorStyles.h>
#include <plynth/core/Library.h>
#include <plynth/core/Items.h>
#include <plynth/core/catalog/BuildChoices.h>
#include <plynth/core/commands/FurnishCommands.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct FurnishOptions {
    std::string project;
    std::string library;
    std::string room;
    std::string preset;
    std::optional<int> seed;
};

// The name of a slot kind in answers.
std::string whereName(FurnishWhere where) {
    switch (where) {
    case FurnishWhere::Wall: return "wall";
    case FurnishWhere::Corner: return "corner";
    case FurnishWhere::InFront: return "in_front";
    case FurnishWhere::Beside: return "beside";
    case FurnishWhere::Centre: return "centre";
    }
    return "wall";
}

// Lists the furnishing presets and their slots. Needs no project.
Answer roomPresets() {
    const std::string command = "room presets";
    Json presets = Json::array();
    for (const FurnishPreset* preset : allFurnishPresets()) {
        Json slots = Json::array();
        for (const FurnishSlot& slot : preset->fillSlots()) {
            Json entry = Json::object();
            entry["id"] = slot.id;
            entry["categories"] = slot.categories;
            entry["where"] = whereName(slot.where);
            entry["target"] = slot.target.empty() ? Json(nullptr) : Json(slot.target);
            entry["count"] = slot.count;
            entry["required"] = slot.required;
            entry["min_room_area"] = slot.minRoomArea;
            slots.push_back(std::move(entry));
        }
        Json item = Json::object();
        item["id"] = std::string(preset->id());
        item["name"] = std::string(preset->name());
        item["room_type"] = std::string(preset->roomType());
        item["slots"] = std::move(slots);
        presets.push_back(std::move(item));
    }
    Json result = Json::object();
    result["presets"] = std::move(presets);
    return success(command, std::move(result));
}

// The furnishing order of a room's interior style: its furniture for the room's type, then (by furnishing itself)
// assets tagged with the style, then Plynth's own items. The usual order when the room has no style or it is not found.
FurnishPreference stylePreference(const Room& room, const std::filesystem::path& libraryRoot) {
    if (!room.interiorStyle) {
        return {};
    }
    const std::filesystem::path styles = sampleStylesFolder();
    const InteriorStyleList list = listInteriorStyles(styles.empty() ? std::filesystem::path() : sampleInteriorStylesFolder(styles),
                                                      libraryInteriorStylesFolder(libraryRoot));
    const InteriorStyle* style = findInteriorStyle(list, *room.interiorStyle);
    if (style == nullptr) {
        return {};
    }
    return furnishPreferenceFor(interiorRoomLook(*style, room.type), plynthItemIds());
}

// Fills a room with a preset's furniture from the library, as one undo step.
Answer roomFurnish(const RunContext& context, const FurnishOptions& options) {
    const std::string command = "room furnish";
    if (options.seed && *options.seed < 0) {
        return failure(command, fail(ErrorCode::InvalidValue, "--seed cannot be negative."));
    }
    const FurnishPreset* named = nullptr;
    if (!options.preset.empty()) {
        named = findFurnishPreset(options.preset);
        if (named == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no furnishing preset " + options.preset +
                                                                  ". Run 'plynth room presets' to list them."));
        }
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const Plan& plan = document.plan();
        const Floor* floor = findFloorContaining(plan, options.room);
        const Room* room = floor == nullptr ? nullptr : findRoom(*floor, options.room);
        if (room == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no room " + options.room + "."));
        }
        const FurnishPreset* preset = named;
        if (preset == nullptr && room->type) {
            preset = furnishPresetForRoomType(*room->type);
        }
        if (preset == nullptr) {
            return failure(command, fail(ErrorCode::InvalidValue,
                                         "No preset suits this room. Give one with --preset (run 'plynth room presets')."));
        }
        Answer failed;
        OpenedCatalog opened;
        if (!openCatalog(command, context, options.library, opened, failed)) {
            return failed;
        }
        const BuildChoices choices = buildChoicesFrom(opened.catalog.get(), nullptr);
        const FurnishPlan planned = planFurnishing(*floor, *room, *preset, choices.assets,
                                                   static_cast<std::uint32_t>(options.seed.value_or(0)),
                                                   stylePreference(*room, opened.paths.root));
        if (!planned.status.ok()) {
            return failure(command, planned.status);
        }
        if (planned.items.empty()) {
            std::string why;
            for (const FurnishSkip& skip : planned.skipped) {
                why += " " + skip.reason;
            }
            return failure(command, fail(ErrorCode::InvalidValue, "Nothing could be placed in room " + room->id + "." + why));
        }
        std::vector<Item> items;
        for (const FurnishedItem& made : planned.items) {
            items.push_back(made.item);
        }
        const Id floorId = floor->id;
        const Id roomId = room->id;
        auto made = std::make_unique<FurnishRoomCommand>(floorId, std::move(items));
        FurnishRoomCommand* raw = made.get();
        Answer refused;
        if (!runCommand(command, document, std::move(made), refused)) {
            return refused;
        }
        const std::vector<Id> ids = raw->itemIds();
        Json placed = Json::array();
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const Item& item = planned.items[i].item;
            Json entry = Json::object();
            entry["id"] = ids[i];
            entry["slot"] = planned.items[i].slot;
            entry["asset"] = item.asset;
            entry["x"] = item.x;
            entry["y"] = item.y;
            entry["rotation"] = item.rotation;
            entry["width"] = item.size.width;
            entry["depth"] = item.size.depth;
            entry["height"] = item.size.height;
            placed.push_back(std::move(entry));
        }
        Json skipped = Json::array();
        for (const FurnishSkip& skip : planned.skipped) {
            Json entry = Json::object();
            entry["slot"] = skip.slot;
            entry["reason"] = skip.reason;
            skipped.push_back(std::move(entry));
        }
        Json result = Json::object();
        result["room"] = roomId;
        result["floor"] = floorId;
        result["preset"] = std::string(preset->id());
        result["placed"] = std::move(placed);
        result["skipped"] = std::move(skipped);
        return success(command, std::move(result));
    });
}

}

std::vector<CommandSpec> furnishCommands() {
    CommandSpec furnish;
    furnish.words = {"room", "furnish"};
    furnish.description = "Fill a room with a preset set of furniture from the library, sized to the room and clear of its "
                          "doors and windows, as one undo step. Every item can be changed afterwards.";
    furnish.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FurnishOptions>();
        addProjectOption(sub, options->project);
        addLibraryOption(sub, options->library);
        sub.add_option("room", options->room, "Id of the room.")->type_name("id")->required();
        sub.add_option("--preset", options->preset,
                       "bedroom, living_room, kitchen or office. Default: the one that suits the room's type.")
            ->type_name("id");
        sub.add_option("--seed", options->seed, "Another number picks other assets of the same kind. Default: 0.")
            ->type_name("number");
        return [options](const RunContext& context) { return roomFurnish(context, *options); };
    };

    CommandSpec presets;
    presets.words = {"room", "presets"};
    presets.description = "List the furnishing presets and the furniture each one places.";
    presets.setup = [](CLI::App&) -> Handler {
        return [](const RunContext&) { return roomPresets(); };
    };

    return {furnish, presets};
}

}
