#include "CatalogCommon.h"

#include "Common.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/TrimProfiles.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/Importer.h>
#include <plynth/core/catalog/MaterialImporter.h>
#include <plynth/core/catalog/MaterialInfo.h>
#include <plynth/core/catalog/MaterialRescan.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <set>

namespace plynth::cli {

namespace {

// The library folder named by the settings, when there is a working one.
std::optional<LibraryPaths> settingsLibrary() {
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok() || !loaded.settings.library || !isLibraryFolder(*loaded.settings.library)) {
        return std::nullopt;
    }
    return libraryPaths(*loaded.settings.library);
}

// True when text starts with a word of two or more letters, digits, _, +, - or . and a colon, the way
// https: and asset_base_id: do. A drive letter has one letter, so C:\chair.fbx is not one.
bool startsWithScheme(const std::string& text) {
    const std::size_t colon = text.find(':');
    if (colon == std::string::npos || colon < 2 || std::isalpha(static_cast<unsigned char>(text.front())) == 0) {
        return false;
    }
    return std::all_of(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(colon), [](char c) {
        const auto u = static_cast<unsigned char>(c);
        return std::isalnum(u) != 0 || c == '_' || c == '+' || c == '-' || c == '.';
    });
}

// Refuses an empty Blender path, so an option that was given never falls back to another Blender.
CLI::Validator notEmptyBlenderPath() {
    return CLI::Validator(
        [](std::string& value) {
            return value.empty() ? std::string("The Blender path is empty. Give the path of blender.exe or leave the option out.")
                                 : std::string();
        },
        "", "NotEmpty");
}

// Registers a library's opening shapes and trim profiles. Each command reads the folder again, so a file added
// since the last command in the same process is found; ids already registered are skipped.
void registerShapes(const LibraryPaths& paths) {
    registerShapeFolder(paths.shapes);
    registerTrimProfileFolder(paths.shapes);
}

}

void addLibraryOption(CLI::App& sub, std::string& value) {
    sub.add_option("--library", value, "Library folder. Default: the one in the settings.")->type_name("folder");
}

bool checkIdArgument(const std::string& command, const std::string& id, Answer& failed) {
    const Status status = checkCatalogId(id);
    if (!status.ok()) {
        failed = failure(command, status);
        return false;
    }
    return true;
}

void addBlenderOption(CLI::App& sub, BlenderOption& value, const std::string& help) {
    value.option = sub.add_option("--blender", value.text, help)->type_name("file")->check(notEmptyBlenderPath());
}

void addBlenderOption(CLI::App& sub, std::string& value) {
    sub.add_option("--blender", value, "The blender.exe to use. Default: the setup check's choice.")
        ->type_name("file")
        ->check(notEmptyBlenderPath());
}

std::optional<std::filesystem::path> blenderOptionPath(const RunContext& context, const BlenderOption& option) {
    if (!option.given()) {
        return std::nullopt;
    }
    // An empty path goes to core as it is. Through userPath it would become the current folder.
    if (option.text.empty()) {
        return std::filesystem::path();
    }
    return userPath(context, option.text);
}

bool refuseEmptyBlender(const std::string& command, const BlenderOption& option, Answer& failed) {
    if (!option.given() || !option.text.empty()) {
        return false;
    }
    // Core never inspects or starts anything for an empty path, so this only asks for its sentence.
    const BlenderChoice choice = chooseBlender(std::filesystem::path(), MachineSettings{});
    failed = failure(command, choice.status.ok()
                                  ? fail(ErrorCode::BlenderNotFound, "--blender was given without a path.")
                                  : choice.status);
    return true;
}

std::filesystem::path userPath(const RunContext& context, const std::string& text) {
    return (context.currentFolder / pathFromUtf8(text)).lexically_normal();
}

bool openCatalog(const std::string& command, const RunContext& context, const std::string& libraryOption,
                 OpenedCatalog& opened, Answer& failed) {
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        failed = failure(command, loaded.status);
        return false;
    }
    opened.settings = loaded.settings;
    std::optional<std::filesystem::path> option;
    if (!libraryOption.empty()) {
        option = userPath(context, libraryOption);
    }
    const LibraryChoice choice = chooseLibrary(option, opened.settings);
    if (!choice.status.ok()) {
        failed = failure(command, choice.status);
        return false;
    }
    opened.paths = choice.paths;
    Status status;
    opened.catalog = AssetCatalog::open(opened.paths, status);
    if (!status.ok()) {
        failed = failure(command, status);
        return false;
    }
    registerShapes(opened.paths);
    useRoomTypes(opened.catalog->roomTypeList());
    return true;
}

bool openMaterialCatalog(const std::string& command, const RunContext& context, const std::string& libraryOption,
                         OpenedMaterialCatalog& opened, Answer& failed) {
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        failed = failure(command, loaded.status);
        return false;
    }
    opened.settings = loaded.settings;
    std::optional<std::filesystem::path> option;
    if (!libraryOption.empty()) {
        option = userPath(context, libraryOption);
    }
    const LibraryChoice choice = chooseLibrary(option, opened.settings);
    if (!choice.status.ok()) {
        failed = failure(command, choice.status);
        return false;
    }
    opened.paths = choice.paths;
    Status status;
    opened.catalog = plynth::openMaterialCatalog(opened.paths, status);
    if (!status.ok() || !opened.catalog) {
        failed = failure(command, status);
        return false;
    }
    return true;
}

bool openMaterialCatalogIfAny(const std::string& command, const RunContext& context,
                              const std::string& libraryOption, OpenedMaterialCatalog& opened, bool& found,
                              Answer& failed) {
    found = false;
    if (libraryOption.empty()) {
        const SettingsLoad loaded = loadSettings();
        if (!loaded.status.ok()) {
            failed = failure(command, loaded.status);
            return false;
        }
        const LibraryChoice choice = chooseLibrary(std::nullopt, loaded.settings);
        if (choice.status.code == ErrorCode::NoLibrary) {
            return true;
        }
    }
    if (!openMaterialCatalog(command, context, libraryOption, opened, failed)) {
        return false;
    }
    found = true;
    return true;
}

bool chooseLibraryFolder(const std::string& command, const RunContext& context, const std::string& libraryOption,
                         MachineSettings& settings, LibraryPaths& paths, Answer& failed) {
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        failed = failure(command, loaded.status);
        return false;
    }
    settings = loaded.settings;
    std::optional<std::filesystem::path> option;
    if (!libraryOption.empty()) {
        option = userPath(context, libraryOption);
    }
    const LibraryChoice choice = chooseLibrary(option, settings);
    if (!choice.status.ok()) {
        failed = failure(command, choice.status);
        return false;
    }
    paths = choice.paths;
    return true;
}

bool isAddressArgument(const RunContext& context, const std::string& text) {
    if (startsWithScheme(text)) {
        return true;
    }
    ImportSource source;
    source.url = text;
    if (pickImporter(source) == nullptr && pickMaterialImporter(source) == nullptr) {
        return false;
    }
    std::error_code ignored;
    return !std::filesystem::exists(userPath(context, text), ignored);
}

bool parseOptionPairs(const std::string& command, const std::vector<std::string>& pairs, nlohmann::ordered_json& out,
                      Answer& failed) {
    out = nlohmann::ordered_json::object();
    for (const std::string& pair : pairs) {
        const std::size_t equals = pair.find('=');
        const std::string key = pair.substr(0, equals);
        const bool badKey = equals == std::string::npos || key.empty() || key.front() == '.' || key.back() == '.' ||
                            key.find("..") != std::string::npos;
        if (badKey) {
            failed = failure(command, fail(ErrorCode::InvalidValue, "--option takes key=value, for example "
                                                                    "quality=high. Got \"" + pair + "\"."));
            return false;
        }
        const std::string text = pair.substr(equals + 1);
        nlohmann::ordered_json value = nlohmann::ordered_json::parse(text, nullptr, false);
        if (value.is_discarded()) {
            value = text;
        }
        nlohmann::ordered_json* node = &out;
        std::size_t start = 0;
        while (true) {
            const std::size_t dot = key.find('.', start);
            const std::string part = key.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
            if (dot == std::string::npos) {
                (*node)[part] = value;
                break;
            }
            if (node->contains(part) && !(*node)[part].is_object()) {
                failed = failure(command, fail(ErrorCode::InvalidValue, "--option " + key + " clashes with another "
                                                                         "--option for the same key."));
                return false;
            }
            node = &(*node)[part];
            start = dot + 1;
        }
    }
    return true;
}

bool makeImportContext(const std::string& command, const RunContext& context, const OpenedCatalog& opened,
                       const BlenderOption& blenderOption, ImportContext& importContext, Answer& failed) {
    const BlenderChoice choice = chooseBlender(blenderOptionPath(context, blenderOption), opened.settings);
    if (!choice.status.ok()) {
        failed = failure(command, choice.status);
        return false;
    }
    importContext.library = opened.paths;
    importContext.blender = choice.install;
    importContext.settings = opened.settings;
    return true;
}

bool makeMaterialImportContext(const std::string& command, const RunContext& context,
                               const OpenedMaterialCatalog& opened, const BlenderOption& blenderOption,
                               ImportContext& importContext, Answer& failed) {
    const BlenderChoice choice = chooseBlender(blenderOptionPath(context, blenderOption), opened.settings);
    if (!choice.status.ok()) {
        failed = failure(command, choice.status);
        return false;
    }
    importContext.library = opened.paths;
    importContext.blender = choice.install;
    importContext.settings = opened.settings;
    return true;
}

Json rescanAndRefresh(const std::string& command, const RunContext& context, OpenedCatalog& opened,
                      const BlenderOption& blenderOption, bool noBlender) {
    const RescanReport report = opened.catalog->rescan();
    std::vector<std::string> refreshed;
    Json refreshFailed = Json::array();
    if (!noBlender && !report.needsRefresh.empty()) {
        ImportContext importContext;
        Answer failed;
        const bool haveBlender = makeImportContext(command, context, opened, blenderOption, importContext, failed);
        for (const std::string& id : report.needsRefresh) {
            Status status = haveBlender ? Status{} : fail(ErrorCode::BlenderNotFound, failed.message);
            if (haveBlender) {
                status = refreshAsset(*opened.catalog, importContext, id).status;
            }
            if (status.ok()) {
                refreshed.push_back(id);
            } else {
                Json item = Json::object();
                item["id"] = id;
                item["code"] = std::string(errorCodeName(status.code));
                item["message"] = status.message;
                refreshFailed.push_back(std::move(item));
            }
        }
    }
    return rescanEntry(report, refreshed, refreshFailed);
}

void registerShapesOf(const LibraryPaths& paths) {
    registerShapes(paths);
}

bool registerShapesFor(const std::string& command, const RunContext& context, const std::string& libraryOption,
                       Answer& failed) {
    if (libraryOption.empty()) {
        registerLibraryShapes();
        return true;
    }
    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        failed = failure(command, loaded.status);
        return false;
    }
    const LibraryChoice choice = chooseLibrary(userPath(context, libraryOption), loaded.settings);
    if (!choice.status.ok()) {
        failed = failure(command, choice.status);
        return false;
    }
    registerShapes(choice.paths);
    return true;
}

void registerLibraryShapes() {
    if (const auto paths = settingsLibrary()) {
        registerShapes(*paths);
    }
}

void useSettingsRoomTypes() {
    if (const auto paths = settingsLibrary()) {
        if (AssetCatalog::useLibraryRoomTypes(*paths).ok()) {
            return;
        }
    }
    useRoomTypes({});
}

// The JSON form of the light of an asset.
Json assetLightEntry(const AssetLight& light) {
    Json entry = Json::object();
    entry["type"] = light.type;
    entry["colour"] = Json::array({light.colour[0], light.colour[1], light.colour[2]});
    entry["power"] = light.power;
    entry["angle"] = light.angle;
    entry["width"] = light.width;
    entry["height"] = light.height;
    entry["offset"] = Json::array({light.offset[0], light.offset[1], light.offset[2]});
    entry["facing"] = Json::array({light.facing[0], light.facing[1], light.facing[2]});
    entry["radius"] = light.radius;
    entry["length"] = light.length;
    entry["bulb_slots"] = light.bulbSlots;
    entry["ies"] = light.ies ? Json(*light.ies) : Json(nullptr);
    entry["ies_brightness"] = light.iesBrightness;
    return entry;
}

// The JSON form of the lights of an asset, in order.
Json assetLightsEntry(const std::vector<AssetLight>& lights) {
    Json list = Json::array();
    for (const AssetLight& light : lights) {
        list.push_back(assetLightEntry(light));
    }
    return list;
}

Json assetEntry(const AssetRecord& record) {
    Json source = Json::object();
    source["kind"] = record.sourceKind;
    source["reference"] = record.sourceReference;
    source["imported_at"] = formatSessionTime(record.importedAt);
    Json size = Json::object();
    size["width"] = record.size.width;
    size["depth"] = record.size.depth;
    size["height"] = record.size.height;
    Json thumbnail = Json::object();
    thumbnail["state"] = std::string(thumbnailStateName(record.thumbnail));
    if (record.thumbnail == ThumbnailState::Ok) {
        thumbnail["file"] = pathToUtf8(record.thumbFile);
    } else {
        thumbnail["file"] = nullptr;
    }
    if (record.thumbnailError.empty()) {
        thumbnail["error"] = nullptr;
    } else {
        thumbnail["error"] = record.thumbnailError;
    }
    Json entry = Json::object();
    entry["id"] = record.id;
    entry["name"] = record.name;
    entry["categories"] = record.categories;
    entry["tags"] = record.tags;
    entry["license"] = record.license;
    const AssetInfoRead info = readAssetInfo(record.folder / pathFromUtf8(kAssetInfoFileName), record.id);
    entry["author"] = info.status.ok() && !info.info.author.empty() ? Json(info.info.author) : Json(nullptr);
    entry["source"] = std::move(source);
    entry["size"] = std::move(size);
    entry["measured"] = isMeasured(record.size);
    entry["triangles"] = record.triangles;
    entry["state"] = std::string(assetStateName(record.state));
    if (record.problem.empty()) {
        entry["problem"] = nullptr;
    } else {
        entry["problem"] = record.problem;
    }
    entry["thumbnail"] = std::move(thumbnail);
    entry["folder"] = pathToUtf8(record.folder);
    if (info.status.ok() && !info.info.lights.empty()) {
        entry["light"] = assetLightEntry(info.info.lights.front());
        entry["lights"] = assetLightsEntry(info.info.lights);
    }
    return entry;
}

Json materialEntry(const MaterialRecord& record) {
    Json source = Json::object();
    source["kind"] = record.sourceKind;
    source["reference"] = record.sourceReference;
    source["imported_at"] = formatSessionTime(record.importedAt);
    Json tile = Json::object();
    tile["width"] = record.tileSize.width;
    tile["height"] = record.tileSize.height;
    Json thumbnail = Json::object();
    thumbnail["state"] = std::string(thumbnailStateName(record.thumbnail));
    if (record.thumbnail == ThumbnailState::Ok) {
        thumbnail["file"] = pathToUtf8(record.thumbFile);
    } else {
        thumbnail["file"] = nullptr;
    }
    if (record.thumbnailError.empty()) {
        thumbnail["error"] = nullptr;
    } else {
        thumbnail["error"] = record.thumbnailError;
    }
    Json entry = Json::object();
    entry["id"] = record.id;
    entry["name"] = record.name;
    entry["groups"] = record.groups;
    entry["tags"] = record.tags;
    entry["class"] = std::string(materialClassName(record.materialClass));
    entry["license"] = record.license;
    const MaterialInfoRead info = readMaterialInfo(record.folder / pathFromUtf8(kMaterialInfoFileName), record.id);
    entry["author"] = info.status.ok() && !info.info.author.empty() ? Json(info.info.author) : Json(nullptr);
    entry["source"] = std::move(source);
    entry["tile_size"] = std::move(tile);
    entry["state"] = std::string(materialStateName(record.state));
    if (record.problem.empty()) {
        entry["problem"] = nullptr;
    } else {
        entry["problem"] = record.problem;
    }
    entry["thumbnail"] = std::move(thumbnail);
    entry["folder"] = pathToUtf8(record.folder);
    return entry;
}

Json materialGroupEntry(const MaterialGroupEntry& entry) {
    Json json = Json::object();
    json["id"] = entry.id;
    json["name"] = entry.name;
    json["built_in"] = entry.builtIn;
    json["materials"] = entry.materialCount;
    return json;
}

Json roomTypeEntry(const RoomTypeEntry& entry) {
    Json json = Json::object();
    json["id"] = entry.id;
    json["name"] = entry.name;
    json["built_in"] = entry.builtIn;
    json["categories"] = entry.categories;
    return json;
}

Json categoryEntry(const CategoryEntry& entry) {
    Json json = Json::object();
    json["id"] = entry.id;
    json["name"] = entry.name;
    json["built_in"] = entry.builtIn;
    json["assets"] = entry.assetCount;
    return json;
}

Json licenseEntry(const LicenseEntry& entry) {
    Json json = Json::object();
    json["id"] = entry.id;
    json["name"] = entry.name;
    json["url"] = entry.url;
    json["redistributable"] = entry.redistributable;
    return json;
}

Json rescanEntry(const RescanReport& report, const std::vector<std::string>& refreshed,
                 const Json& refreshFailed) {
    Json broken = Json::array();
    for (const auto& [folder, status] : report.broken) {
        Json item = Json::object();
        item["folder"] = folder;
        item["code"] = std::string(errorCodeName(status.code));
        item["message"] = status.message;
        broken.push_back(std::move(item));
    }
    Json entry = Json::object();
    entry["added"] = report.added;
    entry["updated"] = report.updated;
    entry["removed"] = report.removed;
    entry["unchanged"] = report.unchanged;
    Json waiting = Json::array();
    for (const std::string& id : report.needsRefresh) {
        if (std::ranges::find(refreshed, id) == refreshed.end()) {
            waiting.push_back(id);
        }
    }
    entry["needs_refresh"] = std::move(waiting);
    entry["refreshed"] = refreshed;
    entry["refresh_failed"] = refreshFailed.is_array() ? refreshFailed : Json::array();
    entry["broken"] = std::move(broken);
    entry["inbox_waiting"] = report.inboxWaiting;
    return entry;
}

std::vector<std::string> splitList(const std::string& text) {
    std::vector<std::string> parts;
    std::string current;
    for (const char c : text) {
        if (c == ',') {
            parts.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    if (!text.empty()) {
        parts.push_back(current);
    }
    for (std::string& part : parts) {
        const auto first = part.find_first_not_of(' ');
        const auto last = part.find_last_not_of(' ');
        part = first == std::string::npos ? std::string() : part.substr(first, last - first + 1);
    }
    return parts;
}

}
