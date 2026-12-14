#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/IesProfiles.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetInfo.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>

namespace plynth::cli {

namespace {

struct FilterOptions {
    std::string library;
    std::string text;
    std::string room;
    std::string category;
    std::vector<std::string> tags;
    std::string license;
    bool uncategorized = false;
    int limit = 0;
};

struct IdOptions {
    std::string library;
    std::string id;
};

struct RemoveAssetOptions {
    std::string library;
    std::string id;
    bool yes = false;
};

struct SetAssetOptions {
    std::string library;
    std::string id;
    std::optional<std::string> name;
    std::optional<std::string> categories;
    std::vector<std::string> addCategories;
    std::vector<std::string> removeCategories;
    std::optional<std::string> tags;
    std::vector<std::string> addTags;
    std::vector<std::string> removeTags;
    std::optional<std::string> license;
    std::optional<std::string> author;
};

struct LightOptions {
    std::string library;
    std::string id;
    std::optional<std::string> type;
    std::optional<std::string> colour;
    std::optional<double> power;
    std::optional<double> angle;
    std::optional<std::string> size;
    std::optional<std::string> offset;
    std::optional<std::string> facing;
    std::optional<double> radius;
    std::optional<double> length;
    std::vector<std::string> bulbSlots;
    bool clearBulbSlots = false;
    bool atBulbs = false;
    std::optional<int> light;
    bool addLight = false;
    std::optional<int> removeLight;
    std::vector<std::string> glowSlots;
    std::optional<std::string> glowColour;
    std::optional<double> glowStrength;
    bool glowAuto = false;
    bool none = false;
    std::optional<std::string> ies;
    std::optional<std::string> iesBrightness;
};

struct RoomAddOptions {
    std::string library;
    std::string id;
    std::string name;
};

struct RoomSetOptions {
    std::string library;
    std::string id;
    std::optional<std::string> name;
    std::optional<std::string> categories;
    std::optional<int> position;
};

struct CategoryOptions {
    std::string library;
    std::string id;
    std::string name;
};

// The unknown-id answer shared by the lookups below.
Answer notFound(const std::string& command, const std::string& what, const std::string& id) {
    return failure(command, fail(ErrorCode::NotFound, "There is no " + what + " " + id + "."));
}

// A query from the filter options. Fails with not_found when a room type, category or license is unknown.
bool buildQuery(const std::string& command, const OpenedCatalog& opened, const FilterOptions& options,
                AssetQuery& query, Answer& failed) {
    query.text = options.text;
    if (!options.room.empty()) {
        const auto rooms = opened.catalog->roomTypes();
        if (std::ranges::none_of(rooms, [&](const RoomTypeEntry& room) { return room.id == options.room; })) {
            failed = notFound(command, "room type", options.room);
            return false;
        }
        query.roomType = options.room;
    }
    if (!options.category.empty()) {
        const auto categories = opened.catalog->categories();
        if (std::ranges::none_of(categories, [&](const CategoryEntry& item) { return item.id == options.category; })) {
            failed = notFound(command, "category", options.category);
            return false;
        }
        query.category = options.category;
    }
    if (!options.license.empty()) {
        const auto licenses = opened.catalog->licenses();
        if (std::ranges::none_of(licenses, [&](const LicenseEntry& item) { return item.id == options.license; })) {
            failed = notFound(command, "license", options.license);
            return false;
        }
        query.license = options.license;
    }
    query.tags = options.tags;
    query.uncategorizedOnly = options.uncategorized;
    if (options.limit < 0) {
        failed = failure(command, fail(ErrorCode::InvalidValue, "The limit cannot be negative."));
        return false;
    }
    query.limit = options.limit;
    return true;
}

// Runs a search or list.
Answer assetsSearch(const std::string& command, const RunContext& context, const FilterOptions& options) {
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    AssetQuery query;
    if (!buildQuery(command, opened, options, query, failed)) {
        return failed;
    }
    Json assets = Json::array();
    for (const AssetRecord& record : opened.catalog->search(query)) {
        assets.push_back(assetEntry(record));
    }
    Json result = Json::object();
    const std::size_t count = assets.size();
    result["assets"] = std::move(assets);
    result["count"] = count;
    return success(command, std::move(result));
}

// One asset in full: its entry plus what its info.json says about the model.
Answer assetsInfo(const RunContext& context, const IdOptions& options) {
    const std::string command = "assets info";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const auto record = opened.catalog->asset(options.id);
    if (!record) {
        return notFound(command, "asset", options.id);
    }
    Json entry = assetEntry(*record);
    const AssetInfoRead read = readAssetInfo(record->folder / std::string(kAssetInfoFileName), record->id);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    Json warnings = Json::array();
    for (const BlenderWarning& warning : read.info.warnings) {
        Json item = Json::object();
        item["code"] = warning.code;
        item["message"] = warning.message;
        warnings.push_back(std::move(item));
    }
    entry["objects"] = read.info.objects;
    entry["materials"] = read.info.materials;
    entry["textures"] = read.info.textures;
    Json parts = Json::array();
    for (const AssetPart& part : read.info.parts.value_or(std::vector<AssetPart>{})) {
        Json item = Json::object();
        item["name"] = part.name;
        item["materials"] = part.materials;
        item["triangles"] = part.triangles;
        parts.push_back(std::move(item));
    }
    entry["parts"] = std::move(parts);
    entry["collision_hulls"] = read.info.collisionHulls;
    entry["warnings"] = std::move(warnings);
    entry["blender_version"] = read.info.blenderVersion;
    entry["source_notes"] = read.info.sourceNotes ? sourceNotesToJson(*read.info.sourceNotes) : Json(nullptr);
    entry["mount"] = read.info.mount ? mountToJson(*read.info.mount) : Json(nullptr);
    return success(command, std::move(entry));
}

// The list after --categories or --tags, then the adds and removes, with repeats dropped.
std::vector<std::string> changedList(std::vector<std::string> current, const std::optional<std::string>& replace,
                                     const std::vector<std::string>& add, const std::vector<std::string>& remove) {
    if (replace) {
        current = splitList(*replace);
    }
    for (const std::string& item : add) {
        current.push_back(item);
    }
    std::erase_if(current, [&](const std::string& item) { return std::ranges::find(remove, item) != remove.end(); });
    std::vector<std::string> unique;
    for (const std::string& item : current) {
        if (std::ranges::find(unique, item) == unique.end()) {
            unique.push_back(item);
        }
    }
    return unique;
}

// Changes the name, categories, tags, license and author of an asset.
Answer assetsSet(const RunContext& context, const SetAssetOptions& options) {
    const std::string command = "assets set";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    const bool categoryChange = options.categories || !options.addCategories.empty() || !options.removeCategories.empty();
    const bool tagChange = options.tags || !options.addTags.empty() || !options.removeTags.empty();
    if (!options.name && !categoryChange && !tagChange && !options.license && !options.author) {
        return badArguments(command, "bad_arguments", "Give at least one option to change. Run 'plynth help'.");
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const auto record = opened.catalog->asset(options.id);
    if (!record) {
        return notFound(command, "asset", options.id);
    }
    AssetEdit edit;
    edit.name = options.name;
    edit.license = options.license;
    edit.author = options.author;
    if (categoryChange) {
        edit.categories =
            changedList(record->categories, options.categories, options.addCategories, options.removeCategories);
    }
    if (tagChange) {
        edit.tags = changedList(record->tags, options.tags, options.addTags, options.removeTags);
    }
    const Status status = opened.catalog->editAsset(options.id, edit);
    if (!status.ok()) {
        return failure(command, status);
    }
    return success(command, assetEntry(*opened.catalog->asset(options.id)));
}

// Reads "a,b" or "a,b,c" into numbers. False for anything else, or a different count.
bool parseNumbers(const std::string& text, std::size_t count, std::vector<double>& out) {
    out.clear();
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = text.find(',', start);
        const std::string part = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        try {
            std::size_t used = 0;
            const double value = std::stod(part, &used);
            if (used != part.size() || !std::isfinite(value)) {
                return false;
            }
            out.push_back(value);
        } catch (const std::exception&) {
            return false;
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return out.size() == count;
}

// Shows, sets or clears the real lights an asset carries and the glow of its materials. Options change the lights that
// are there, or start from one light with the defaults; --light picks one light, --add-light adds one and --remove-light
// removes one; --none removes them all. New bulb slots, or --at-bulbs, put a light at each measured piece of the bulb
// slots (issue 294) unless --offset is given. With no option the command shows the lights.
Answer assetsLight(const RunContext& context, const LightOptions& options) {
    const std::string command = "assets light";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    const bool lightChange = options.type || options.colour || options.power || options.angle || options.size ||
                             options.offset || options.facing || options.radius || options.length ||
                             !options.bulbSlots.empty() || options.clearBulbSlots || options.atBulbs || options.addLight ||
                             options.ies || options.iesBrightness;
    const bool glowChange = !options.glowSlots.empty() || options.glowColour || options.glowStrength || options.glowAuto;
    if (options.none && (lightChange || glowChange || options.light || options.removeLight)) {
        return badArguments(command, "bad_arguments", "--none cannot be used with the other options.");
    }
    if (options.removeLight && (lightChange || options.light)) {
        return badArguments(command, "bad_arguments", "--remove-light cannot be used with the options that change a light.");
    }
    if (options.addLight && options.light) {
        return badArguments(command, "bad_arguments", "--add-light cannot be used with --light.");
    }
    if (options.light && !lightChange) {
        return badArguments(command, "bad_arguments", "--light picks the light that the other options change; give one of them.");
    }
    if ((options.glowColour || options.glowStrength) && options.glowSlots.empty()) {
        return badArguments(command, "bad_arguments", "--glow-colour and --glow-strength need --glow-slot.");
    }
    if (!options.glowSlots.empty() && !options.glowColour && !options.glowStrength && !options.glowAuto) {
        return badArguments(command, "bad_arguments", "--glow-slot needs --glow-colour, --glow-strength or --glow-auto.");
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const auto record = opened.catalog->asset(options.id);
    if (!record) {
        return notFound(command, "asset", options.id);
    }
    const AssetInfoRead read = readAssetInfo(record->folder / pathFromUtf8(kAssetInfoFileName), record->id);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    const auto hasMaterial = [&](const std::string& name) {
        return std::find(read.info.materials.begin(), read.info.materials.end(), name) != read.info.materials.end();
    };
    std::vector<AnswerWarning> warnings;
    std::vector<AssetLight> lights = read.info.lights;
    std::vector<AssetGlow> glows = read.info.glows;
    AssetEdit edit;
    if (options.removeLight) {
        const int number = *options.removeLight;
        if (number < 1 || number > static_cast<int>(lights.size())) {
            return failure(command, fail(ErrorCode::NotFound, "The asset has no light " + std::to_string(number) + "."));
        }
        lights.erase(lights.begin() + (number - 1));
        edit.lights = lights;
    }
    if (lightChange) {
        if (lights.empty() && !options.addLight) {
            lights.push_back(AssetLight{});
        }
        std::vector<std::size_t> targets;
        if (options.addLight) {
            lights.push_back(AssetLight{});
            targets.push_back(lights.size() - 1);
        } else if (options.light) {
            const int number = *options.light;
            if (number < 1 || number > static_cast<int>(lights.size())) {
                return failure(command, fail(ErrorCode::NotFound, "The asset has no light " + std::to_string(number) + "."));
            }
            targets.push_back(static_cast<std::size_t>(number - 1));
        } else {
            for (std::size_t i = 0; i < lights.size(); ++i) {
                targets.push_back(i);
            }
        }
        if (options.offset && targets.size() > 1) {
            return badArguments(command, "bad_arguments", "The asset carries several lights: give --light with --offset.");
        }
        std::vector<double> numbers;
        std::array<double, 3> colour{};
        std::array<double, 2> size{};
        std::array<double, 3> offset{};
        std::array<double, 3> facing{};
        if (options.colour) {
            if (!parseNumbers(*options.colour, 3, numbers)) {
                return failure(command, fail(ErrorCode::InvalidValue, "--colour must be three numbers as r,g,b."));
            }
            colour = {numbers[0], numbers[1], numbers[2]};
        }
        if (options.size) {
            if (!parseNumbers(*options.size, 2, numbers)) {
                return failure(command, fail(ErrorCode::InvalidValue, "--size must be two numbers as width,height."));
            }
            size = {numbers[0], numbers[1]};
        }
        if (options.offset) {
            if (!parseNumbers(*options.offset, 3, numbers)) {
                return failure(command, fail(ErrorCode::InvalidValue, "--offset must be three numbers as x,y,z."));
            }
            offset = {numbers[0], numbers[1], numbers[2]};
        }
        if (options.facing) {
            if (!parseNumbers(*options.facing, 3, numbers)) {
                return failure(command, fail(ErrorCode::InvalidValue, "--facing must be three numbers as x,y,z."));
            }
            facing = {numbers[0], numbers[1], numbers[2]};
        }
        // Without --light, --power is what the asset gives in all, shared by its lights as they share it now.
        double shared = 0.0;
        for (const std::size_t i : targets) {
            shared += lights[i].power;
        }
        for (const std::size_t i : targets) {
            AssetLight& light = lights[i];
            if (options.type) {
                light.type = *options.type;
            }
            if (options.colour) {
                light.colour = colour;
            }
            if (options.power) {
                light.power = targets.size() == 1 ? *options.power
                              : shared > 0.0      ? *options.power * light.power / shared
                                                  : *options.power / static_cast<double>(targets.size());
            }
            if (options.angle) {
                light.angle = *options.angle;
            }
            if (options.size) {
                light.width = size[0];
                light.height = size[1];
            }
            if (options.offset) {
                light.offset = offset;
            }
            if (options.facing) {
                light.facing = facing;
            }
            if (options.radius) {
                light.radius = *options.radius;
            }
            if (options.length) {
                light.length = *options.length;
            }
            if (options.clearBulbSlots) {
                light.bulbSlots.clear();
            }
            for (const std::string& slot : options.bulbSlots) {
                if (std::find(light.bulbSlots.begin(), light.bulbSlots.end(), slot) == light.bulbSlots.end()) {
                    light.bulbSlots.push_back(slot);
                }
            }
            std::sort(light.bulbSlots.begin(), light.bulbSlots.end());
            if (options.ies) {
                if (*options.ies == "none") {
                    light.ies.reset();
                } else if (!findIesProfile(opened.paths.root, *options.ies)) {
                    return failure(command, fail(ErrorCode::NotFound, "There is no IES profile " + *options.ies +
                                                                          ". Run 'plynth ies list' to see them."));
                } else {
                    light.ies = *options.ies;
                }
            }
            if (options.iesBrightness) {
                light.iesBrightness = *options.iesBrightness == "on";
            }
            for (const std::string& slot : light.bulbSlots) {
                if (!hasMaterial(slot)) {
                    return failure(command, fail(ErrorCode::InvalidValue, "The asset has no material named \"" + slot + "\"."));
                }
            }
        }
        // New bulb slots or --at-bulbs put a light at each measured piece of the bulb slots, shaped by it.
        const bool place = (options.atBulbs || !options.bulbSlots.empty()) && !options.offset;
        if (place) {
            const AssetLight& first = lights[targets.front()];
            if (!read.info.pieces) {
                warnings.push_back({"not_measured", "The pieces of " + options.id + " are not measured yet, so its light stays at "
                                                    "its offset. Run plynth assets thumbnail " + options.id +
                                                    " to measure them, then give --at-bulbs."});
            } else if (bulbPieces(*read.info.pieces, first.bulbSlots).empty()) {
                warnings.push_back({"no_bulb_piece", "The bulb slots of " + options.id + " have no measured piece, so the light "
                                                     "stays at its offset."});
            } else {
                AssetLight base = first;
                base.power = 0.0;
                for (const std::size_t i : targets) {
                    base.power += lights[i].power;
                }
                const std::vector<AssetLight> placed = lightsAtBulbs(base, *read.info.pieces, !options.type);
                std::vector<AssetLight> kept;
                for (std::size_t i = 0; i < lights.size(); ++i) {
                    if (std::find(targets.begin(), targets.end(), i) == targets.end()) {
                        kept.push_back(lights[i]);
                    } else if (i == targets.front()) {
                        kept.insert(kept.end(), placed.begin(), placed.end());
                    }
                }
                lights = std::move(kept);
            }
        }
        edit.lights = lights;
    }
    if (glowChange) {
        if (options.glowAuto && options.glowSlots.empty()) {
            glows.clear();
        }
        std::array<double, 3> glowColour{};
        if (options.glowColour) {
            std::vector<double> numbers;
            if (!parseNumbers(*options.glowColour, 3, numbers)) {
                return failure(command, fail(ErrorCode::InvalidValue, "--glow-colour must be three numbers as r,g,b."));
            }
            glowColour = {numbers[0], numbers[1], numbers[2]};
        }
        for (const std::string& slot : options.glowSlots) {
            if (!hasMaterial(slot)) {
                return failure(command, fail(ErrorCode::InvalidValue, "The asset has no material named \"" + slot + "\"."));
            }
            auto found = std::find_if(glows.begin(), glows.end(), [&](const AssetGlow& glow) { return glow.slot == slot; });
            if (options.glowAuto) {
                if (found != glows.end()) {
                    glows.erase(found);
                }
                continue;
            }
            if (found == glows.end()) {
                glows.push_back(AssetGlow{slot, std::nullopt, std::nullopt});
                found = glows.end() - 1;
            }
            if (options.glowColour) {
                found->colour = glowColour;
            }
            if (options.glowStrength) {
                found->strength = *options.glowStrength;
            }
        }
        std::sort(glows.begin(), glows.end(), [](const AssetGlow& a, const AssetGlow& b) { return a.slot < b.slot; });
        edit.glows = glows;
    }
    if (options.none) {
        edit.clearLight = true;
    }
    if (edit.lights || edit.glows || edit.clearLight) {
        const Status status = opened.catalog->editAsset(options.id, edit);
        if (!status.ok()) {
            return failure(command, status);
        }
    }
    const AssetInfoRead after = readAssetInfo(record->folder / pathFromUtf8(kAssetInfoFileName), record->id);
    Json result = Json::object();
    result["asset"] = options.id;
    const bool carries = after.status.ok() && !after.info.lights.empty();
    result["light"] = carries ? assetLightEntry(after.info.lights.front()) : Json(nullptr);
    result["lights"] = after.status.ok() ? assetLightsEntry(after.info.lights) : Json::array();
    Json glowList = Json::array();
    if (after.status.ok()) {
        for (const AssetGlowLook& look : assetGlowLooks(after.info.lights, after.info.glows, after.info.pieces)) {
            const bool own = std::any_of(after.info.glows.begin(), after.info.glows.end(),
                                         [&](const AssetGlow& glow) { return glow.slot == look.slot; });
            glowList.push_back(Json{{"slot", look.slot},
                                    {"colour", Json::array({look.colour[0], look.colour[1], look.colour[2]})},
                                    {"strength", look.nits},
                                    {"own", own}});
        }
    }
    result["glows"] = std::move(glowList);
    result["measured"] = after.status.ok() && after.info.pieces.has_value();
    Answer answer = success(command, std::move(result));
    answer.warnings = std::move(warnings);
    return answer;
}

// Deletes an asset's folder and index row. Needs --yes.
Answer assetsRemove(const RunContext& context, const RemoveAssetOptions& options) {
    const std::string command = "assets remove";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    if (!options.yes) {
        return badArguments(command, "bad_arguments",
                            "Removing an asset deletes its folder and cannot be undone. Add --yes to confirm.");
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const Status status = opened.catalog->removeAsset(options.id);
    if (!status.ok()) {
        return failure(command, status);
    }
    Json result = Json::object();
    result["removed"] = options.id;
    return success(command, std::move(result));
}

// Lists the room types of the library.
Answer assetsRooms(const RunContext& context, const std::string& library) {
    const std::string command = "assets rooms";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, library, opened, failed)) {
        return failed;
    }
    Json rooms = Json::array();
    for (const RoomTypeEntry& entry : opened.catalog->roomTypes()) {
        rooms.push_back(roomTypeEntry(entry));
    }
    Json result = Json::object();
    result["room_types"] = std::move(rooms);
    return success(command, std::move(result));
}

// The entry of one room type, after a change.
Answer roomEntryAnswer(const std::string& command, const AssetCatalog& catalog, const std::string& id) {
    for (const RoomTypeEntry& entry : catalog.roomTypes()) {
        if (entry.id == id) {
            return success(command, roomTypeEntry(entry));
        }
    }
    return notFound(command, "room type", id);
}

// Adds a room type.
Answer roomAdd(const RunContext& context, const RoomAddOptions& options) {
    const std::string command = "assets room add";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const Status status = opened.catalog->addRoomType(options.id, options.name);
    if (!status.ok()) {
        return failure(command, status);
    }
    return roomEntryAnswer(command, *opened.catalog, options.id);
}

// Renames a room type, replaces its categories or moves it in the list.
Answer roomSet(const RunContext& context, const RoomSetOptions& options) {
    const std::string command = "assets room set";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    if (!options.name && !options.categories && !options.position) {
        return badArguments(command, "bad_arguments", "Give at least one option to change. Run 'plynth help'.");
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const std::vector<RoomTypeEntry> before = opened.catalog->roomTypes();
    if (std::ranges::none_of(before, [&](const RoomTypeEntry& entry) { return entry.id == options.id; })) {
        return notFound(command, "room type", options.id);
    }
    if (options.name) {
        const Status status = opened.catalog->renameRoomType(options.id, *options.name);
        if (!status.ok()) {
            return failure(command, status);
        }
    }
    if (options.categories) {
        const Status status = opened.catalog->setRoomTypeCategories(options.id, splitList(*options.categories));
        if (!status.ok()) {
            return failure(command, status);
        }
    }
    if (options.position) {
        const Status status = opened.catalog->moveRoomType(options.id, *options.position);
        if (!status.ok()) {
            return failure(command, status);
        }
    }
    return roomEntryAnswer(command, *opened.catalog, options.id);
}

// Removes a room type.
Answer roomRemove(const RunContext& context, const IdOptions& options) {
    const std::string command = "assets room remove";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const Status status = opened.catalog->removeRoomType(options.id);
    if (!status.ok()) {
        return failure(command, status);
    }
    Json result = Json::object();
    result["removed"] = options.id;
    return success(command, std::move(result));
}

// Lists the categories with how many assets hold each.
Answer assetsCategories(const RunContext& context, const std::string& library) {
    const std::string command = "assets categories";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, library, opened, failed)) {
        return failed;
    }
    Json categories = Json::array();
    for (const CategoryEntry& entry : opened.catalog->categories()) {
        categories.push_back(categoryEntry(entry));
    }
    Json result = Json::object();
    result["categories"] = std::move(categories);
    return success(command, std::move(result));
}

// The entry of one category, after a change.
Answer categoryEntryAnswer(const std::string& command, const AssetCatalog& catalog, const std::string& id) {
    for (const CategoryEntry& entry : catalog.categories()) {
        if (entry.id == id) {
            return success(command, categoryEntry(entry));
        }
    }
    return notFound(command, "category", id);
}

// Adds a category.
Answer categoryAdd(const RunContext& context, const CategoryOptions& options) {
    const std::string command = "assets category add";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const Status status = opened.catalog->addCategory(options.id, options.name);
    if (!status.ok()) {
        return failure(command, status);
    }
    return categoryEntryAnswer(command, *opened.catalog, options.id);
}

// Renames a category.
Answer categorySet(const RunContext& context, const CategoryOptions& options) {
    const std::string command = "assets category set";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const Status status = opened.catalog->renameCategory(options.id, options.name);
    if (!status.ok()) {
        return failure(command, status);
    }
    return categoryEntryAnswer(command, *opened.catalog, options.id);
}

// Removes a category and says which assets lost it.
Answer categoryRemove(const RunContext& context, const IdOptions& options) {
    const std::string command = "assets category remove";
    Answer badId;
    if (!checkIdArgument(command, options.id, badId)) {
        return badId;
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    AssetQuery query;
    query.category = options.id;
    std::vector<std::string> changed;
    for (const AssetRecord& record : opened.catalog->search(query)) {
        changed.push_back(record.id);
    }
    const Status status = opened.catalog->removeCategory(options.id);
    if (!status.ok()) {
        return failure(command, status);
    }
    Json result = Json::object();
    result["removed"] = options.id;
    result["assets_changed"] = changed;
    return success(command, std::move(result));
}

// Lists the licenses.
Answer assetsLicenses(const RunContext& context, const std::string& library) {
    const std::string command = "assets licenses";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, library, opened, failed)) {
        return failed;
    }
    Json licenses = Json::array();
    for (const LicenseEntry& entry : opened.catalog->licenses()) {
        licenses.push_back(licenseEntry(entry));
    }
    Json result = Json::object();
    result["licenses"] = std::move(licenses);
    return success(command, std::move(result));
}

// Adds the filter options shared by assets search and assets list.
void addFilterOptions(CLI::App& sub, FilterOptions& options) {
    addLibraryOption(sub, options.library);
    sub.add_option("--room", options.room, "Only assets in categories of this room type.")->type_name("id");
    sub.add_option("--category", options.category, "Only assets in this category.")->type_name("id");
    sub.add_option("--tag", options.tags, "Only assets with this tag. Repeat to require several.")
        ->type_name("tag");
    sub.add_option("--license", options.license, "Only assets with this license.")->type_name("id");
    sub.add_flag("--uncategorized", options.uncategorized, "Only assets without a category.");
    sub.add_option("--limit", options.limit, "Show at most this many assets.")->type_name("number");
}

// Adds the library option and the id argument shared by the id commands.
void addIdOptions(CLI::App& sub, IdOptions& options, const std::string& what) {
    addLibraryOption(sub, options.library);
    sub.add_option("id", options.id, "Id of the " + what + ".")->type_name("id")->required();
}

}

std::vector<CommandSpec> assetCommands() {
    CommandSpec search;
    search.words = {"assets", "search"};
    search.description = "Search the assets by words and filters.";
    search.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FilterOptions>();
        sub.add_option("text", options->text, "Words to find at the start of a name, id, tag or category.")
            ->type_name("text");
        addFilterOptions(sub, *options);
        return [options](const RunContext& context) { return assetsSearch("assets search", context, *options); };
    };

    CommandSpec list;
    list.words = {"assets", "list"};
    list.description = "List the assets, with the same filters as search.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FilterOptions>();
        addFilterOptions(sub, *options);
        return [options](const RunContext& context) { return assetsSearch("assets list", context, *options); };
    };

    CommandSpec info;
    info.words = {"assets", "info"};
    info.description = "Show one asset with its objects, materials, textures and warnings.";
    info.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IdOptions>();
        addIdOptions(sub, *options, "asset");
        return [options](const RunContext& context) { return assetsInfo(context, *options); };
    };

    CommandSpec set;
    set.words = {"assets", "set"};
    set.description = "Change an asset's name, categories, tags or license.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SetAssetOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the asset.")->type_name("id")->required();
        sub.add_option("--name", options->name, "New name.")->type_name("text");
        sub.add_option("--categories", options->categories, "Replace the categories. Empty clears them.")
            ->type_name("a,b");
        sub.add_option("--add-category", options->addCategories, "Add a category. Repeatable.")->type_name("id");
        sub.add_option("--remove-category", options->removeCategories, "Remove a category. Repeatable.")
            ->type_name("id");
        sub.add_option("--tags", options->tags, "Replace the tags. Empty clears them.")->type_name("a,b");
        sub.add_option("--add-tag", options->addTags, "Add a tag. Repeatable.")->type_name("tag");
        sub.add_option("--remove-tag", options->removeTags, "Remove a tag. Repeatable.")->type_name("tag");
        sub.add_option("--license", options->license, "License id.")->type_name("id");
        sub.add_option("--author", options->author, "Who made it, at most 120 characters. An empty text clears it.")
            ->type_name("text");
        return [options](const RunContext& context) { return assetsSet(context, *options); };
    };

    CommandSpec lightSpec;
    lightSpec.words = {"assets", "light"};
    lightSpec.description = "Show, set or remove the real lights an asset carries (point, spot or rect) at its bulbs, and the glow of its materials.";
    lightSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LightOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the asset.")->type_name("id")->required();
        sub.add_option("--type", options->type, "Light type. Default: point.")
            ->type_name("point|spot|rect")
            ->check(CLI::IsMember({"point", "spot", "rect"}));
        sub.add_option("--colour", options->colour, "Red, green and blue from 0 to 1. Default: 1,0.9,0.8.")->type_name("r,g,b");
        sub.add_option("--power", options->power, "LED watts (about 100 lumens each), 0 to 100000. Default: 10.")->type_name("watts");
        sub.add_option("--angle", options->angle, "Spot: the full cone in degrees, above 0 up to 180. Default: 60.")
            ->type_name("degrees");
        sub.add_option("--size", options->size, "Rect: width and height in metres. Default: 0.2,0.2.")->type_name("w,h");
        sub.add_option("--offset", options->offset,
                       "Where the bulb is from the asset's pivot (bottom centre), as x,y,z in metres in the asset's own "
                       "frame (x right, y back, z up). Default: 0,0,0.5.")
            ->type_name("x,y,z");
        sub.add_option("--facing", options->facing,
                       "The way a spot or rect shines, in the asset's own frame. Default: 0,0,-1 (down).")
            ->type_name("x,y,z");
        sub.add_option("--bulb-slot", options->bulbSlots,
                       "A material of the asset that glows with the light: the bulb, tube or diffuser. Repeatable.")
            ->type_name("material");
        sub.add_flag("--clear-bulb-slots", options->clearBulbSlots, "Make no material of the asset glow with the light.");
        sub.add_option("--radius", options->radius, "Point and spot: the bulb's radius in metres, 0 to 10, for soft "
                                                     "shadows. Default: 0, a light from a point.")
            ->type_name("metres");
        sub.add_option("--length", options->length, "Point: the length of a tube along --facing in metres, 0 to 100. "
                                                     "Default: 0.")
            ->type_name("metres");
        sub.add_flag("--at-bulbs", options->atBulbs,
                     "Put a light at each measured piece of the bulb slots, shaped by it: a rounded bulb gives a point "
                     "light with its radius, a tube a point light with its length, a flat panel a rect light. New "
                     "bulb slots do this too unless --offset is given; --type keeps that type.");
        sub.add_option("--light", options->light, "Change only this light, counted from 1. Without it the options "
                                                   "change every light and --power is what they give in all.")
            ->type_name("number");
        sub.add_flag("--add-light", options->addLight, "Add a light with the defaults and the other options.");
        sub.add_option("--remove-light", options->removeLight, "Remove this light, counted from 1.")->type_name("number");
        sub.add_option("--glow-slot", options->glowSlots,
                       "A material whose glow --glow-colour, --glow-strength or --glow-auto sets. Repeatable.")
            ->type_name("material");
        sub.add_option("--glow-colour", options->glowColour,
                       "The glow colour of the --glow-slot materials, red, green and blue from 0 to 1. Default: the "
                       "colour of their light.")
            ->type_name("r,g,b");
        sub.add_option("--glow-strength", options->glowStrength,
                       "The glow of the --glow-slot materials in nits (candela per square metre), 0 to 10000000. "
                       "Default: their light's lumens over pi times their area.")
            ->type_name("nits");
        sub.add_flag("--glow-auto", options->glowAuto,
                     "Let the --glow-slot materials, or every material without --glow-slot, glow as their lights do.");
        sub.add_option("--ies", options->ies,
                       "The IES profile that shapes the light in Unreal: one of Plynth's own or one imported with "
                       "'plynth ies import', or none.")
            ->type_name("profile|none");
        sub.add_option("--ies-brightness", options->iesBrightness,
                       "on takes the brightness from the IES profile, off (the default) from --power.")
            ->type_name("on|off")
            ->check(CLI::IsMember({"on", "off"}));
        sub.add_flag("--none", options->none, "Remove every light and glow.");
        return [options](const RunContext& context) { return assetsLight(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"assets", "remove"};
    remove.description = "Delete an asset and its folder. Needs --yes.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveAssetOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the asset.")->type_name("id")->required();
        sub.add_flag("--yes", options->yes, "Confirm the deletion.");
        return [options](const RunContext& context) { return assetsRemove(context, *options); };
    };

    CommandSpec rooms;
    rooms.words = {"assets", "rooms"};
    rooms.description = "List the room types of the library with their categories.";
    rooms.setup = [](CLI::App& sub) -> Handler {
        auto library = std::make_shared<std::string>();
        addLibraryOption(sub, *library);
        return [library](const RunContext& context) { return assetsRooms(context, *library); };
    };

    CommandSpec roomAddSpec;
    roomAddSpec.words = {"assets", "room", "add"};
    roomAddSpec.description = "Add a room type.";
    roomAddSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RoomAddOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the new room type.")->type_name("id")->required();
        sub.add_option("--name", options->name, "Name shown to the user.")->type_name("text")->required();
        return [options](const RunContext& context) { return roomAdd(context, *options); };
    };

    CommandSpec roomSetSpec;
    roomSetSpec.words = {"assets", "room", "set"};
    roomSetSpec.description = "Rename a room type, replace its categories or move it in the list.";
    roomSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RoomSetOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the room type.")->type_name("id")->required();
        sub.add_option("--name", options->name, "New name.")->type_name("text");
        sub.add_option("--categories", options->categories, "Replace the categories.")->type_name("a,b");
        sub.add_option("--position", options->position, "Place in the list, from 0.")->type_name("number");
        return [options](const RunContext& context) { return roomSet(context, *options); };
    };

    CommandSpec roomRemoveSpec;
    roomRemoveSpec.words = {"assets", "room", "remove"};
    roomRemoveSpec.description = "Remove a room type.";
    roomRemoveSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IdOptions>();
        addIdOptions(sub, *options, "room type");
        return [options](const RunContext& context) { return roomRemove(context, *options); };
    };

    CommandSpec categories;
    categories.words = {"assets", "categories"};
    categories.description = "List the categories with how many assets hold each.";
    categories.setup = [](CLI::App& sub) -> Handler {
        auto library = std::make_shared<std::string>();
        addLibraryOption(sub, *library);
        return [library](const RunContext& context) { return assetsCategories(context, *library); };
    };

    CommandSpec categoryAddSpec;
    categoryAddSpec.words = {"assets", "category", "add"};
    categoryAddSpec.description = "Add a category.";
    categoryAddSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CategoryOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the new category.")->type_name("id")->required();
        sub.add_option("--name", options->name, "Name shown to the user.")->type_name("text")->required();
        return [options](const RunContext& context) { return categoryAdd(context, *options); };
    };

    CommandSpec categorySetSpec;
    categorySetSpec.words = {"assets", "category", "set"};
    categorySetSpec.description = "Rename a category.";
    categorySetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CategoryOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the category.")->type_name("id")->required();
        sub.add_option("--name", options->name, "New name.")->type_name("text")->required();
        return [options](const RunContext& context) { return categorySet(context, *options); };
    };

    CommandSpec categoryRemoveSpec;
    categoryRemoveSpec.words = {"assets", "category", "remove"};
    categoryRemoveSpec.description = "Remove a category from the list and from every asset that has it.";
    categoryRemoveSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<IdOptions>();
        addIdOptions(sub, *options, "category");
        return [options](const RunContext& context) { return categoryRemove(context, *options); };
    };

    CommandSpec licenses;
    licenses.words = {"assets", "licenses"};
    licenses.description = "List the licenses an asset can have.";
    licenses.setup = [](CLI::App& sub) -> Handler {
        auto library = std::make_shared<std::string>();
        addLibraryOption(sub, *library);
        return [library](const RunContext& context) { return assetsLicenses(context, *library); };
    };

    return {search,         list,           info,           set,           lightSpec,      remove,
            rooms,          roomAddSpec,    roomSetSpec,    roomRemoveSpec, categories,
            categoryAddSpec, categorySetSpec, categoryRemoveSpec, licenses};
}

}
