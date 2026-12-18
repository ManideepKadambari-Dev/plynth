#include "plynth/core/EngineLibrary.h"
#include "plynth/core/EngineLibrarySend.h"

#include "../FileIo.h"
#include "../Fnv.h"
#include "../catalog/MapExtras.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/BlenderJob.h"
#include "plynth/core/BuildPartial.h"
#include "plynth/core/ExportMaterials.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialInfo.h"
#include "plynth/core/native/LibraryGlb.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <tuple>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kDoneFileName = "export.json";
constexpr std::string_view kMakingPrefix = ".making-";
constexpr std::string_view kTexturePrefix = "T_";
constexpr std::string_view kAssetsCacheFolder = "assets";
constexpr std::string_view kMaterialsCacheFolder = "materials";

// 16 hex digits of a number.
std::string hex16(std::uint64_t value)
{
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(value));
    return std::string(out, 16);
}

// True for a letter or digit of plain ASCII.
bool isAsciiAlnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// The text with every character other than a letter, digit or "_" as "_", as the export names slots.
std::string sanitized(std::string_view text)
{
    std::string out;
    for (const char c : text) out.push_back(isAsciiAlnum(c) || c == '_' ? c : '_');
    return out;
}

// An id such as "oak_planks" as "OakPlanks".
std::string pascalCase(std::string_view text)
{
    std::string out;
    bool start = true;
    for (const char c : text) {
        if (!isAsciiAlnum(c)) {
            start = true;
            continue;
        }
        out.push_back(start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
        start = false;
    }
    return out;
}

// A material name without the number Blender adds to a repeated name, such as ".001".
std::string withoutBlenderNumber(const std::string& name)
{
    if (name.size() > 4 && name[name.size() - 4] == '.' &&
        std::all_of(name.end() - 3, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return name.substr(0, name.size() - 4);
    }
    return name;
}

// True when a variant puts a library material on the asset's material of this name: by its own name, number and all
// (issue 284), or by the name without its number, as the export task matches it too.
bool overridden(const std::map<std::string, std::string>& overrides, const std::string& name)
{
    return overrides.count(name) != 0 || overrides.count(withoutBlenderNumber(name)) != 0;
}

// A folder or file as text for a job: absolute, forward slashes.
std::string absoluteText(const fs::path& path)
{
    std::error_code ec;
    fs::path absolute = fs::absolute(path, ec);
    if (ec) absolute = path;
    return pathToUtf8(absolute.lexically_normal());
}

// The folder of the cached exports.
fs::path cacheRoot(const LibraryPaths& library)
{
    return library.root / pathFromUtf8(kLibraryCacheFolder);
}

// File hashes kept by size and write time in <library>/cache/keys.json, so a file is read again only when it changed.
class FileHashes {
public:
    explicit FileHashes(const LibraryPaths& library) : file_(cacheRoot(library) / pathFromUtf8(kLibraryKeysFileName))
    {
        std::ifstream in(file_, std::ios::binary);
        if (!in) return;
        const Json parsed = Json::parse(in, nullptr, false);
        if (parsed.is_object() && parsed.contains("files") && parsed["files"].is_object()) files_ = parsed["files"];
    }

    // The first 16 hex digits of the file's SHA-256, kept by size and time unless remember is false. Empty when the
    // file cannot be read.
    std::string hash(const fs::path& path, bool remember = true)
    {
        std::error_code ec;
        const std::uintmax_t size = fs::file_size(path, ec);
        if (ec) return {};
        const long long time = static_cast<long long>(fs::last_write_time(path, ec).time_since_epoch().count());
        if (ec) return {};
        const std::string name = pathToUtf8(path.lexically_normal());
        if (remember) {
            const auto found = files_.find(name);
            if (found != files_.end() && found->is_object() && found->value("size", -1LL) == static_cast<long long>(size) &&
                found->value("time", 0LL) == time && found->contains("hash") && (*found)["hash"].is_string()) {
                return (*found)["hash"].get<std::string>();
            }
        }
        const FileHash computed = sha256OfFile(path);
        if (!computed.status.ok() || computed.sha256.size() < 16) return {};
        const std::string text = computed.sha256.substr(0, 16);
        if (remember) {
            files_[name] = Json{{"size", static_cast<long long>(size)}, {"time", time}, {"hash", text}};
            dirty_ = true;
        }
        return text;
    }

    // Writes the file when something was added. A failure is ignored: the hashes are then found again next time.
    void save()
    {
        if (!dirty_) return;
        std::error_code ec;
        fs::create_directories(file_.parent_path(), ec);
        Json json = Json::object();
        json["files"] = files_;
        fileio::writeAtomic(file_, json.dump(1) + "\n");
        dirty_ = false;
    }

private:
    fs::path file_;
    Json files_ = Json::object();
    bool dirty_ = false;
};

// Every regular file under a folder, sorted, as folder-relative text.
std::vector<std::string> filesUnder(const fs::path& folder)
{
    std::vector<std::string> out;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return out;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        out.push_back(pathToUtf8(fs::relative(it->path(), folder, ec).lexically_normal()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Adds one "|name=hash" part to the text for each listed file of an item folder. False when a file cannot be read.
bool addFiles(FileHashes& hashes, const fs::path& item, const std::vector<std::string>& names, std::string& text)
{
    for (const std::string& name : names) {
        const std::string hash = hashes.hash(item / pathFromUtf8(name));
        if (hash.empty()) return false;
        text += "|" + name + "=" + hash;
    }
    return true;
}

// The files that make a library asset look as it does. A converted asset is its asset.glb and everything under
// textures/; one that is not converted yet is its asset.blend and its maps, as before.
std::vector<std::string> assetFiles(const LibraryPaths& library, std::string_view id, const fs::path& item)
{
    std::vector<std::string> names;
    if (assetGlbState(library, id) == AssetGlbState::Current) {
        names = {std::string(kAssetGlbFileName), std::string(kAssetInfoFileName)};
        for (const std::string& file : filesUnder(item / pathFromUtf8(kAssetTexturesFolder))) names.push_back(std::string(kAssetTexturesFolder) + "/" + file);
        return names;
    }
    names = {std::string(kAssetBlendFileName), std::string(kAssetInfoFileName)};
    for (const std::string& file : filesUnder(item / pathFromUtf8(kAssetMapsFolder))) names.push_back(std::string(kAssetMapsFolder) + "/" + file);
    return names;
}

// The files that make a library material look as it does.
std::vector<std::string> materialFiles(const fs::path& item)
{
    std::vector<std::string> names{std::string(kMaterialInfoFileName)};
    for (const std::string& file : filesUnder(item / pathFromUtf8(kMaterialTexturesFolder))) names.push_back(std::string(kMaterialTexturesFolder) + "/" + file);
    return names;
}

// The content key, with the hashes kept in the given cache.
LibraryKey keyWith(FileHashes& hashes, const LibraryPaths& library, LibraryEntryKind kind, std::string_view id,
                   const LibraryAssetVariant& variant, const ExportShaping& shaping, const ExportBudget& budget)
{
    LibraryKey out;
    const fs::path item = (kind == LibraryEntryKind::Asset ? library.assetItems : library.materialItems) / pathFromUtf8(id);
    std::error_code ec;
    if (!fs::is_directory(item, ec)) {
        out.status = fail(ErrorCode::NotFound, "The library has no " + std::string(libraryEntryKindName(kind)) + " " + std::string(id) + ".");
        return out;
    }
    std::string text = "export" + std::to_string(kLibraryExportVersion) + "|" + std::string(libraryEntryKindName(kind)) + "|" + std::string(id) +
                       "|unreal|orm" + (shaping.packOrm ? "1" : "0") + "|max" +
                       (budget.textureSize ? std::to_string(*budget.textureSize) : std::string("full")) + "|small" +
                       (budget.smallItemTextureSize ? std::to_string(*budget.smallItemTextureSize) : std::string("full"));
    bool read = addFiles(hashes, item, kind == LibraryEntryKind::Asset ? assetFiles(library, id, item) : materialFiles(item), text);
    if (kind == LibraryEntryKind::Asset) {
        text += "|hidden";
        for (const std::string& part : variant.hiddenParts) text += "|" + part;
        text += "|materials";
        for (const auto& [slot, material] : variant.materials) {
            const fs::path materialItem = library.materialItems / pathFromUtf8(material);
            if (!fs::is_directory(materialItem, ec)) {
                out.status = fail(ErrorCode::NotFound, "The library has no material " + material + ".");
                return out;
            }
            text += "|" + slot + "=" + material;
            read = addFiles(hashes, materialItem, materialFiles(materialItem), text) && read;
        }
    }
    if (!read) {
        out.status = fail(ErrorCode::CannotRead, "A file of " + std::string(id) + " in the library could not be read.");
        return out;
    }
    out.key = hex16(detail::fnv1a(text));
    return out;
}

// The size of an image and its bit depth, from its header. Zero for a format that is not read.
struct ImageFacts {
    int width = 0;
    int height = 0;
    int bits = 8;
};

// Reads the header of a PNG or JPEG file.
ImageFacts imageFacts(const fs::path& file)
{
    ImageFacts facts;
    std::ifstream in(file, std::ios::binary);
    if (!in) return facts;
    unsigned char head[26] = {};
    in.read(reinterpret_cast<char*>(head), sizeof head);
    const auto big = [&](int at) { return (head[at] << 24) | (head[at + 1] << 16) | (head[at + 2] << 8) | head[at + 3]; };
    if (in.gcount() >= 25 && head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') {
        facts.width = big(16);
        facts.height = big(20);
        facts.bits = head[24] == 16 ? 16 : 8;
        return facts;
    }
    if (head[0] == 0xFF && head[1] == 0xD8) {
        in.clear();
        in.seekg(2);
        for (int guard = 0; guard < 200 && in; ++guard) {
            int marker = in.get();
            while (marker == 0xFF && in) marker = in.get();
            if (!in) break;
            unsigned char len[2];
            in.read(reinterpret_cast<char*>(len), 2);
            const int size = (len[0] << 8) | len[1];
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                unsigned char frame[5];
                in.read(reinterpret_cast<char*>(frame), 5);
                facts.height = (frame[1] << 8) | frame[2];
                facts.width = (frame[3] << 8) | frame[4];
                return facts;
            }
            in.seekg(size - 2, std::ios::cur);
        }
    }
    return facts;
}

// True for the channels whose texture is colour data.
bool isColourRole(const std::string& role)
{
    return role == "base_color" || role == "emission" || role == "specular_tint" || role == "sheen_tint";
}

// Reads a JSON file. A null value when it cannot be read or is not JSON.
Json readJsonFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return nullptr;
    Json json = Json::parse(in, nullptr, false);
    if (json.is_discarded()) return nullptr;
    return json;
}

// The path of a map as the job writes it, null when the map is not there.
Json mapPath(const MaterialMap& map, const fs::path& folder)
{
    if (map.origin == MapOrigin::None || map.file.empty()) return nullptr;
    return absoluteText(folder / pathFromUtf8(map.file));
}

// The "maps" object of a job, as the build job writes it: the six channels, null when there is none, and the extra
// channels only when set.
Json mapsToJson(const MaterialMaps& maps, const fs::path& folder)
{
    Json json = Json::object();
    for (const MapChannel channel : allMapChannels()) json[std::string(mapChannelName(channel))] = mapPath(materialMap(maps, channel), folder);
    for (const MapChannel channel : extraMapChannels()) {
        const Json path = mapPath(materialMap(maps, channel), folder);
        if (!path.is_null()) json[std::string(mapChannelName(channel))] = path;
    }
    return json;
}

// The built material form of a set of maps, for the materials file.
BuiltMaterial builtFrom(const std::string& name, const std::string& asset, const std::string& material, const MaterialMaps& maps,
                        const fs::path& folder)
{
    BuiltMaterial built;
    built.name = name;
    built.asset = asset;
    built.material = material;
    const auto file = [&](const MaterialMap& map) { return map.origin == MapOrigin::None || map.file.empty() ? fs::path() : folder / pathFromUtf8(map.file); };
    built.baseColor = file(maps.baseColor);
    built.normal = file(maps.normal);
    built.roughness = file(maps.roughness);
    built.metallic = file(maps.metallic);
    built.opacity = file(maps.opacity);
    built.occlusion = file(maps.occlusion);
    built.alphaMode = built.opacity.empty() ? AlphaMode::Opaque : AlphaMode::Blend;
    for (const MapChannel channel : extraMapChannels()) {
        const fs::path extra = file(materialMap(maps, channel));
        if (!extra.empty()) built.extraMaps[channel] = extra;
    }
    built.surfaceValues = maps.surface;
    return built;
}

// The texture budget of a job.
Json budgetJson(const ExportBudget& budget)
{
    const auto cap = [](const std::optional<int>& size) { return size ? Json(*size) : Json(nullptr); };
    return Json{{"max_size", cap(budget.textureSize)}, {"small_item_max_size", cap(budget.smallItemTextureSize)}, {"small_item_size", kSmallItemSize}};
}

// Reads a cached export from its done file. Empty when the file is missing or not a valid one.
std::optional<LibraryExport> readDone(const fs::path& folder)
{
    const Json json = readJsonFile(folder / pathFromUtf8(kDoneFileName));
    if (!json.is_object()) return std::nullopt;
    try {
        LibraryExport out;
        const auto kind = libraryEntryKindFromName(json.at("kind").get<std::string>());
        if (!kind) return std::nullopt;
        out.kind = *kind;
        out.id = json.at("id").get<std::string>();
        out.key = json.at("key").get<std::string>();
        out.variant = json.at("variant").get<std::string>();
        out.folder = folder;
        out.meshFile = json.at("mesh_file").get<std::string>();
        out.materialsFile = json.at("materials_file").get<std::string>();
        for (const Json& mesh : json.at("meshes")) {
            out.meshes.push_back(mesh.at("name").get<std::string>());
            out.translucent.push_back(mesh.at("translucent").get<bool>());
            out.triangles.push_back(mesh.at("triangles").get<long long>());
        }
        std::error_code ec;
        if (!fs::is_regular_file(folder / pathFromUtf8(out.materialsFile), ec)) return std::nullopt;
        if (!out.meshFile.empty() && !fs::is_regular_file(folder / pathFromUtf8(out.meshFile), ec)) return std::nullopt;
        return out;
    } catch (const Json::exception&) {
        return std::nullopt;
    }
}

// The done file of an export, with the variant it was made for so the clean step can work out its key again.
Json doneJson(const LibraryExport& e, const LibraryAssetVariant& variant)
{
    Json meshes = Json::array();
    for (std::size_t i = 0; i < e.meshes.size(); ++i) {
        meshes.push_back(Json{{"name", e.meshes[i]}, {"translucent", i < e.translucent.size() && e.translucent[i]},
                              {"triangles", i < e.triangles.size() ? e.triangles[i] : 0LL}});
    }
    Json hidden = Json::array();
    for (const std::string& part : variant.hiddenParts) hidden.push_back(part);
    Json materials = Json::array();
    for (const auto& [slot, material] : variant.materials) materials.push_back(Json{{"slot", slot}, {"material", material}});
    return Json{{"format", "plynth-library-export"}, {"version", kLibraryExportVersion}, {"kind", std::string(libraryEntryKindName(e.kind))},
                {"id", e.id}, {"key", e.key}, {"variant", e.variant}, {"mesh_file", e.meshFile}, {"materials_file", e.materialsFile},
                {"meshes", std::move(meshes)}, {"hidden_parts", std::move(hidden)}, {"materials", std::move(materials)}};
}

// The variant a done file was made for.
LibraryAssetVariant variantOfDone(const Json& json)
{
    LibraryAssetVariant variant;
    if (json.contains("hidden_parts") && json["hidden_parts"].is_array()) {
        for (const Json& part : json["hidden_parts"]) {
            if (part.is_string()) variant.hiddenParts.push_back(part.get<std::string>());
        }
    }
    if (json.contains("materials") && json["materials"].is_array()) {
        for (const Json& pair : json["materials"]) {
            if (pair.is_object() && pair.value("slot", "") != "") variant.materials.emplace_back(pair.value("slot", ""), pair.value("material", ""));
        }
    }
    return variant;
}

// What one export needs from the library to be made.
struct ExportInput {
    Json params;
    std::vector<BuiltMaterial> built;
    std::string materialsStem; // the materials file is <materialsStem>_materials.json
    std::string building;
};

// Works out the job params and the built materials of one wanted entry.
Status makeInput(const LibraryExportRequest& request, const LibraryWanted& wanted, const std::string& variantName, const fs::path& output,
                 ExportInput& out)
{
    const LibraryPaths& library = request.library;
    Json params = Json::object();
    params["profile"] = std::string(exportProfileName(request.profile));
    params["output_folder"] = absoluteText(output);
    params["kind"] = std::string(libraryEntryKindName(wanted.kind));
    params["id"] = wanted.id;
    if (wanted.kind == LibraryEntryKind::Material) {
        const fs::path folder = library.materialItems / pathFromUtf8(wanted.id);
        const MaterialInfoRead info = readMaterialInfo(folder / pathFromUtf8(kMaterialInfoFileName), wanted.id);
        if (!info.status.ok()) return info.status;
        params["maps"] = mapsToJson(info.info.maps, folder);
        if (const Json surface = mapextras::surfaceToJson(info.info.maps); !surface.is_null()) params["maps"]["surface"] = surface;
        const std::string pascal = pascalCase(wanted.id);
        out.built.push_back(builtFrom(pascal, {}, wanted.id, info.info.maps, folder));
        out.materialsStem = pascal;
        out.building = pascal;
    } else {
        const fs::path folder = library.assetItems / pathFromUtf8(wanted.id);
        const AssetInfoRead info = readAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), wanted.id);
        if (!info.status.ok()) return info.status;
        const std::string pascal = pascalCase(wanted.id);
        std::map<std::string, std::string> overrides(wanted.variant.materials.begin(), wanted.variant.materials.end());
        // Issue 290: the bulb of a lamp asset glows in the engine too, in nits that follow the level's light scale.
        const std::vector<AssetGlowLook> glows = assetGlowLooks(info.info.lights, info.info.glows, info.info.pieces);
        Json materials = Json::array();
        for (const AssetMaterial& material : info.info.materialMaps) {
            Json entry = Json::object();
            entry["name"] = material.name;
            entry["maps"] = mapsToJson(material.maps, folder);
            if (const Json surface = mapextras::surfaceToJson(material.maps); !surface.is_null()) entry["surface"] = surface;
            if (!material.uvMap.empty()) entry["uv_map"] = material.uvMap;
            materials.push_back(std::move(entry));
            if (!overridden(overrides, material.name)) {
                out.built.push_back(builtFrom(material.name, wanted.id, {}, material.maps, folder));
                out.built.back().source = material.source;
                out.built.back().sourceName = material.name;
                for (const AssetGlowLook& glow : glows) {
                    if (glow.slot != material.name && glow.slot != withoutBlenderNumber(material.name)) continue;
                    out.built.back().emissionColour = glow.colour;
                    out.built.back().emissionStrength = glow.nits;
                    out.built.back().glowFollowsLights = true;
                }
            }
        }
        Json variant = Json::object();
        Json hidden = Json::array();
        for (const std::string& part : wanted.variant.hiddenParts) hidden.push_back(part);
        variant["hidden_parts"] = std::move(hidden);
        Json slots = Json::object();
        for (const auto& [slot, materialId] : wanted.variant.materials) {
            const fs::path materialFolder = library.materialItems / pathFromUtf8(materialId);
            const MaterialInfoRead materialInfo = readMaterialInfo(materialFolder / pathFromUtf8(kMaterialInfoFileName), materialId);
            if (!materialInfo.status.ok()) return materialInfo.status;
            Json slotMaps = mapsToJson(materialInfo.info.maps, materialFolder);
            if (const Json surface = mapextras::surfaceToJson(materialInfo.info.maps); !surface.is_null()) slotMaps["surface"] = surface;
            slots[slot] = Json{{"id", materialId}, {"maps", std::move(slotMaps)}};
            out.built.push_back(builtFrom(pascal + "_" + sanitized(slot), {}, materialId, materialInfo.info.maps, materialFolder));
        }
        variant["materials"] = std::move(slots);
        params["blend_file"] = absoluteText(folder / pathFromUtf8(kAssetBlendFileName));
        params["collection"] = wanted.id;
        params["materials"] = std::move(materials);
        params["variant"] = std::move(variant);
        if (!glows.empty()) {
            Json glowList = Json::array();
            for (const AssetGlowLook& glow : glows) {
                glowList.push_back(Json{{"slot", glow.slot},
                                        {"colour", Json::array({glow.colour[0], glow.colour[1], glow.colour[2]})},
                                        {"strength", glowBlenderStrength(glow.nits)}});
            }
            params["glows"] = std::move(glowList);
        }
        params["mesh_name"] = "SM_" + pascal + (variantName.empty() ? std::string() : "_" + variantName);
        params["texture_prefix"] = std::string(kTexturePrefix);
        out.materialsStem = pascal + (variantName.empty() ? std::string() : "_" + variantName);
        out.building = pascal;
    }
    params["texture_budget"] = budgetJson(request.budget);
    params["pack_orm"] = request.shaping.packOrm;
    out.params = std::move(params);
    return {};
}

// Fills the library references and the texture hashes of a materials set whose files are in a folder.
void tagMaterialSet(ExportMaterialSet& set, FileHashes& hashes, const fs::path& folder, const std::string& key,
                    const std::map<std::string, std::string>& materialKeys)
{
    for (ExportMaterial& m : set.materials) {
        if (!m.asset.empty()) {
            m.library = LibraryRef{LibraryEntryKind::Asset, m.asset, key};
        } else if (!m.material.empty()) {
            const auto found = materialKeys.find(m.material);
            m.library = LibraryRef{LibraryEntryKind::Material, m.material, found == materialKeys.end() ? key : found->second};
        }
        const auto add = [&](const std::string& channel, const std::string& file) {
            if (file.empty()) return;
            const std::string hash = hashes.hash(folder / pathFromUtf8(file), false);
            if (!hash.empty()) m.textureHashes[channel] = hash;
        };
        for (const MapChannel channel : allMapChannels()) add(std::string(mapChannelName(channel)), m.textures[static_cast<std::size_t>(channel)]);
        add("orm", m.ormTexture);
        for (const auto& [channel, file] : m.extraTextures) add(std::string(mapChannelName(channel)), file);
    }
}

// What finishing one export gives back: the export, or a status.
struct MadeOne {
    Status status;
    LibraryExport made;
};

// One export being made: its place in the request, its key and folders, and its job entry.
struct Pending {
    std::size_t index = 0;
    std::string key;
    std::string variantName;
    fs::path finalFolder;
    fs::path temp;
    ExportInput input;
};

// Makes the temporary folder of one export in the cache and works out its job entry.
Status startOne(const LibraryExportRequest& request, const LibraryWanted& wanted, Pending& pending)
{
    std::error_code ec;
    pending.temp = pending.finalFolder.parent_path() / pathFromUtf8(std::string(kMakingPrefix) + pending.key);
    fs::remove_all(pending.temp, ec);
    fs::create_directories(pending.temp, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The library cache folder " + pathToUtf8(pending.temp) + " could not be made.");
    const Status made = makeInput(request, wanted, pending.variantName, pending.temp, pending.input);
    if (!made.ok()) fs::remove_all(pending.temp, ec);
    return made;
}

// Reads what Blender wrote for one export, writes its materials file and done marker and renames its temporary
// folder into place.
MadeOne finishOne(const LibraryExportRequest& request, FileHashes& hashes, const LibraryWanted& wanted, const Pending& pending,
                  const Json& output)
{
    MadeOne result;
    std::error_code ec;
    const auto giveUp = [&](Status status) {
        fs::remove_all(pending.temp, ec);
        result.status = std::move(status);
        return result;
    };
    LibraryExport made;
    made.kind = wanted.kind;
    made.id = wanted.id;
    made.key = pending.key;
    made.variant = pending.variantName;
    std::vector<std::string> textureNames;
    try {
        if (output.contains("mesh_file") && output["mesh_file"].is_string()) made.meshFile = output["mesh_file"].get<std::string>();
        for (const Json& mesh : output.at("meshes")) {
            made.meshes.push_back(mesh.at("name").get<std::string>());
            made.translucent.push_back(mesh.at("translucent").get<bool>());
            made.triangles.push_back(mesh.at("triangles").get<long long>());
        }
        for (const Json& texture : output.at("texture_files")) textureNames.push_back(texture.at("file").get<std::string>());
    } catch (const Json::exception&) {
        return giveUp(fail(ErrorCode::BlenderFailed, "The library export of " + wanted.id + " gave an answer Plynth cannot read."));
    }
    if (wanted.kind == LibraryEntryKind::Asset && made.meshFile.empty()) {
        return giveUp(fail(ErrorCode::BlenderFailed, "The library export of " + wanted.id + " wrote no mesh file."));
    }

    const ExportInput& input = pending.input;
    ExportMaterialSet set = exportMaterialSet(input.built, {}, {}, textureNames, kTexturePrefix, request.library);
    std::map<std::string, std::string> materialKeys;
    for (const BuiltMaterial& m : input.built) {
        if (m.material.empty() || materialKeys.count(m.material)) continue;
        materialKeys[m.material] = keyWith(hashes, request.library, LibraryEntryKind::Material, m.material, {}, request.shaping, request.budget).key;
    }
    tagMaterialSet(set, hashes, pending.temp, pending.key, materialKeys);
    made.materialsFile = input.materialsStem + std::string(kExportMaterialsSuffix);
    const std::string text = exportMaterialsToJson(set, input.building).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    if (const Status written = fileio::writeAtomic(pending.temp / pathFromUtf8(made.materialsFile), text); !written.ok()) return giveUp(written);
    made.folder = pending.finalFolder;
    if (const Status written = fileio::writeAtomic(pending.temp / pathFromUtf8(kDoneFileName), doneJson(made, wanted.variant).dump(2) + "\n");
        !written.ok()) {
        return giveUp(written);
    }
    fs::remove_all(pending.finalFolder, ec);
    fs::rename(pending.temp, pending.finalFolder, ec);
    if (ec) return giveUp(fail(ErrorCode::CannotWrite, "The library cache folder " + pathToUtf8(pending.finalFolder) + " could not be made."));
    result.made = std::move(made);
    return result;
}

// Makes every pending export in one Blender session (issue 172) and gives one status for each, in order. A
// failed entry does not stop the others; a failed session fails them all. The warnings of the session are added.
std::vector<Status> makeAll(const LibraryExportRequest& request, FileHashes& hashes, std::vector<Pending>& pending,
                            std::vector<std::optional<LibraryExport>>& made, std::vector<BlenderWarning>& warnings,
                            const std::function<void(const BlenderProgress&)>& onProgress, std::stop_token stop)
{
    std::vector<Status> out(pending.size());
    if (pending.empty()) return out;
    std::error_code ec;
    const std::string jobId = newJobId("library");
    const fs::path work = pending.front().temp.parent_path() / pathFromUtf8(std::string(kMakingPrefix) + pending.front().key + "-work");
    Json entries = Json::array();
    for (const Pending& p : pending) entries.push_back(p.input.params);
    const Json job = makeBlenderJob(kExportLibraryManyTask, jobId, work / pathFromUtf8(kResultFileName), Json{{"entries", std::move(entries)}});
    // Each entry keeps the time a job of its own had.
    BlenderRunOptions options = request.run;
    options.timeout = request.run.timeout * static_cast<long long>(pending.size());
    const BlenderJobRun run = runBlenderJob(request.blender.executable, job, work, options, onProgress, stop);
    Status session = run.status;
    const Json* list = nullptr;
    if (session.ok()) {
        const BlenderResultHeader header = readBlenderResultHeader(run.result, kExportLibraryManyTask, jobId);
        session = header.status;
        warnings.insert(warnings.end(), header.warnings.begin(), header.warnings.end());
        if (session.ok()) {
            const Json& output = run.result["output"];
            if (output.contains("entries") && output["entries"].is_array() && output["entries"].size() == pending.size()) {
                list = &output["entries"];
            } else {
                session = fail(ErrorCode::BlenderFailed, "The library export gave an answer Plynth cannot read.");
            }
        }
    }
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const LibraryWanted& wanted = request.wanted[pending[i].index];
        if (!session.ok()) {
            out[i] = session;
            fs::remove_all(pending[i].temp, ec);
            continue;
        }
        const Json& entry = (*list)[i];
        if (!entry.is_object() || entry.value("id", std::string()) != wanted.id || !entry.value("ok", false)) {
            std::string message = "The library export of " + wanted.id + " gave an answer Plynth cannot read.";
            if (entry.is_object() && entry.contains("error") && entry["error"].is_object() && entry["error"].contains("message") &&
                entry["error"]["message"].is_string()) {
                message = entry["error"]["message"].get<std::string>();
            }
            out[i] = fail(ErrorCode::BlenderFailed, message);
            fs::remove_all(pending[i].temp, ec);
            continue;
        }
        if (!entry.contains("output") || !entry["output"].is_object()) {
            out[i] = fail(ErrorCode::BlenderFailed, "The library export of " + wanted.id + " gave an answer Plynth cannot read.");
            fs::remove_all(pending[i].temp, ec);
            continue;
        }
        MadeOne one = finishOne(request, hashes, wanted, pending[i], entry["output"]);
        out[i] = one.status;
        if (one.status.ok()) made[pending[i].index] = std::move(one.made);
    }
    fs::remove_all(work, ec);
    return out;
}

// The cached export folder of one key.
fs::path exportFolder(const LibraryPaths& library, const std::string& link, LibraryEntryKind kind, const std::string& id, const std::string& key)
{
    return cacheRoot(library) / pathFromUtf8(link) / pathFromUtf8(kind == LibraryEntryKind::Asset ? kAssetsCacheFolder : kMaterialsCacheFolder) /
           pathFromUtf8(id) / pathFromUtf8(key);
}

// The size of everything under a folder.
long long folderBytes(const fs::path& folder)
{
    long long total = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) total += static_cast<long long>(it->file_size(ec));
    }
    return total;
}

// The sub folders of a folder, sorted.
std::vector<fs::path> subFolders(const fs::path& folder)
{
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec)) out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Adds the textures of one materials file to a list, once by file, with the channel, colour space, depth and size.
void addTexturesOf(const fs::path& materialsFile, FileHashes& hashes, std::set<std::string>& seen, std::vector<LibraryTexture>& out)
{
    const Json doc = readJsonFile(materialsFile);
    if (!doc.is_object() || !doc.contains("materials") || !doc["materials"].is_array()) return;
    const fs::path folder = materialsFile.parent_path();
    for (const Json& entry : doc["materials"]) {
        if (!entry.is_object() || !entry.contains("textures") || !entry["textures"].is_object()) continue;
        for (const auto& [role, file] : entry["textures"].items()) {
            if (!file.is_string() || file.get<std::string>().empty()) continue;
            const fs::path path = (folder / pathFromUtf8(file.get<std::string>())).lexically_normal();
            const std::string name = pathToUtf8(path);
            std::error_code ec;
            if (!fs::is_regular_file(path, ec) || !seen.insert(name).second) continue;
            const std::string hash = hashes.hash(path);
            if (hash.empty()) continue;
            const ImageFacts facts = imageFacts(path);
            LibraryTexture texture;
            texture.hash = hash;
            texture.file = path;
            texture.role = role;
            texture.colourSpace = isColourRole(role) ? "srgb" : "linear";
            texture.bits = facts.bits;
            texture.width = facts.width;
            texture.height = facts.height;
            out.push_back(std::move(texture));
        }
    }
}

}

// Gives "" for the plain asset, otherwise 6 hex digits of the variant's content.
std::string libraryVariantName(const LibraryAssetVariant& variant)
{
    if (variant.hiddenParts.empty() && variant.materials.empty()) return {};
    std::string text = "hidden";
    for (const std::string& part : variant.hiddenParts) text += "|" + part;
    text += "|materials";
    for (const auto& [slot, material] : variant.materials) text += "|" + slot + "=" + material;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(detail::fnv1a(text)));
    return std::string(out, 6);
}

// Works out the content key of one library item.
LibraryKey libraryContentKey(const LibraryPaths& library, LibraryEntryKind kind, std::string_view id, const LibraryAssetVariant& variant,
                             const ExportShaping& shaping, const ExportBudget& budget)
{
    FileHashes hashes(library);
    LibraryKey key = keyWith(hashes, library, kind, id, variant, shaping, budget);
    hashes.save();
    return key;
}

// Gives the manifest in its file form.
Json libraryManifestToJson(const std::vector<LibraryExport>& exports, const std::vector<LibraryTexture>& textures)
{
    Json assets = Json::array();
    Json materials = Json::array();
    for (const LibraryExport& e : exports) {
        if (e.kind == LibraryEntryKind::Asset) {
            Json meshes = Json::array();
            for (std::size_t i = 0; i < e.meshes.size(); ++i) {
                meshes.push_back(Json{{"name", e.meshes[i]},
                                      {"translucent", i < e.translucent.size() && e.translucent[i]},
                                      {"triangles", i < e.triangles.size() ? e.triangles[i] : 0LL}});
            }
            Json asset = Json{{"id", e.id},
                              {"key", e.key},
                              {"variant", e.variant},
                              {"folder", pathToUtf8(e.folder)},
                              {"mesh_file", e.meshFile},
                              {"meshes", std::move(meshes)},
                              {"materials_file", e.materialsFile}};
            if (e.pluginBuilt) asset["plugin_built"] = true;
            assets.push_back(std::move(asset));
        } else {
            materials.push_back(Json{{"id", e.id}, {"key", e.key}, {"folder", pathToUtf8(e.folder)}, {"materials_file", e.materialsFile}});
        }
    }
    Json list = Json::array();
    for (const LibraryTexture& t : textures) {
        list.push_back(Json{{"hash", t.hash},
                            {"file", pathToUtf8(t.file)},
                            {"role", t.role},
                            {"colour_space", t.colourSpace},
                            {"bits", t.bits},
                            {"width", t.width},
                            {"height", t.height}});
    }
    Json json = Json::object();
    json["format"] = std::string(kLibraryManifestFormat);
    json["version"] = kLibraryManifestVersion;
    json["assets"] = std::move(assets);
    json["materials"] = std::move(materials);
    json["textures"] = std::move(list);
    return json;
}

// Makes sure every wanted entry has its cached export. The missing ones are made in one Blender session. As
// before, the first entry that fails stops the outcome there: its status is the outcome's, and the exports listed
// are those before it.
LibraryExportOutcome prepareLibraryExports(const LibraryExportRequest& request, const std::function<void(const BlenderProgress&)>& onProgress,
                                           std::stop_token stop)
{
    LibraryExportOutcome outcome;
    FileHashes hashes(request.library);
    std::vector<std::optional<LibraryExport>> made(request.wanted.size());
    std::vector<Pending> pending;
    std::size_t stopAt = request.wanted.size();
    Status stopStatus;
    for (std::size_t i = 0; i < request.wanted.size(); ++i) {
        const LibraryWanted& wanted = request.wanted[i];
        if (stop.stop_requested()) {
            stopAt = i;
            stopStatus = fail(ErrorCode::Cancelled, "The library export was stopped.");
            break;
        }
        const LibraryKey key = keyWith(hashes, request.library, wanted.kind, wanted.id, wanted.variant, request.shaping, request.budget);
        if (!key.status.ok()) {
            stopAt = i;
            stopStatus = key.status;
            break;
        }
        Pending one;
        one.index = i;
        one.key = key.key;
        one.variantName = wanted.kind == LibraryEntryKind::Asset ? libraryVariantName(wanted.variant) : std::string();
        one.finalFolder = exportFolder(request.library, request.link, wanted.kind, wanted.id, key.key);
        if (request.reuse) {
            if (std::optional<LibraryExport> cached = readDone(one.finalFolder)) {
                made[i] = std::move(cached);
                ++outcome.reused;
                continue;
            }
        }
        if (const Status started = startOne(request, wanted, one); !started.ok()) {
            stopAt = i;
            stopStatus = started;
            break;
        }
        pending.push_back(std::move(one));
    }
    const std::vector<Status> statuses = makeAll(request, hashes, pending, made, outcome.warnings, onProgress, stop);
    std::vector<std::optional<Status>> failed(request.wanted.size());
    for (std::size_t k = 0; k < pending.size(); ++k) {
        if (statuses[k].ok()) ++outcome.made;
        else failed[pending[k].index] = statuses[k];
    }
    for (std::size_t i = 0; i < request.wanted.size(); ++i) {
        if (i == stopAt) {
            outcome.status = stopStatus;
            break;
        }
        if (failed[i]) {
            outcome.status = *failed[i];
            break;
        }
        if (made[i]) outcome.exports.push_back(std::move(*made[i]));
    }
    hashes.save();
    return outcome;
}

// Finds what the building uses of the library.
std::vector<LibraryWanted> libraryWantedFromFiles(const LibraryPaths& library, const fs::path& materialsFile, const fs::path& reportFile)
{
    std::vector<LibraryWanted> out;
    std::error_code ec;
    if (!materialsFile.empty()) {
        const Json doc = readJsonFile(materialsFile);
        std::set<std::string> seen;
        if (doc.is_object() && doc.contains("materials") && doc["materials"].is_array()) {
            for (const Json& entry : doc["materials"]) {
                if (!entry.is_object() || !entry.contains("material") || !entry["material"].is_string()) continue;
                const std::string id = entry["material"].get<std::string>();
                if (id.empty() || !seen.insert(id).second) continue;
                if (!fs::is_directory(library.materialItems / pathFromUtf8(id), ec)) continue;
                LibraryWanted wanted;
                wanted.kind = LibraryEntryKind::Material;
                wanted.id = id;
                out.push_back(std::move(wanted));
            }
        }
    }
    if (!reportFile.empty()) {
        const Json report = readJsonFile(reportFile);
        const Json* parts = nullptr;
        if (report.is_object()) {
            if (report.contains("parts") && report["parts"].is_object()) {
                parts = &report["parts"];
            } else if (report.contains("output") && report["output"].is_object() && report["output"].contains("parts") &&
                       report["output"]["parts"].is_object()) {
                parts = &report["output"]["parts"];
            }
        }
        if (parts && parts->contains("assets") && (*parts)["assets"].is_array()) {
            std::set<std::pair<std::string, std::string>> seen;
            for (const Json& entry : (*parts)["assets"]) {
                if (!entry.is_object() || !entry.contains("asset") || !entry["asset"].is_string()) continue;
                LibraryWanted wanted;
                wanted.kind = LibraryEntryKind::Asset;
                wanted.id = entry["asset"].get<std::string>();
                if (entry.contains("hidden_parts") && entry["hidden_parts"].is_array()) {
                    for (const Json& part : entry["hidden_parts"]) {
                        if (part.is_string()) wanted.variant.hiddenParts.push_back(part.get<std::string>());
                    }
                }
                if (entry.contains("materials") && entry["materials"].is_object()) {
                    for (const auto& [slot, material] : entry["materials"].items()) {
                        if (material.is_string()) wanted.variant.materials.emplace_back(slot, material.get<std::string>());
                    }
                }
                std::sort(wanted.variant.hiddenParts.begin(), wanted.variant.hiddenParts.end());
                std::sort(wanted.variant.materials.begin(), wanted.variant.materials.end());
                if (!fs::is_directory(library.assetItems / pathFromUtf8(wanted.id), ec)) continue;
                if (!seen.insert({wanted.id, libraryVariantName(wanted.variant)}).second) continue;
                out.push_back(std::move(wanted));
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const LibraryWanted& a, const LibraryWanted& b) {
        return std::make_tuple(static_cast<int>(a.kind), a.id, libraryVariantName(a.variant)) <
               std::make_tuple(static_cast<int>(b.kind), b.id, libraryVariantName(b.variant));
    });
    return out;
}

// Exports what the building needs of the library and writes the manifest.
LibrarySendOutcome sendLibrary(const LibrarySendRequest& request, const std::function<void(const BlenderProgress&)>& onProgress,
                               std::stop_token stop)
{
    LibrarySendOutcome outcome;
    LibraryExportRequest exports = request.exports;
    exports.wanted = libraryWantedFromFiles(exports.library, request.materialsFile, request.reportFile);
    const LibraryExportOutcome prepared = prepareLibraryExports(exports, onProgress, stop);
    outcome.made = prepared.made;
    outcome.reused = prepared.reused;
    outcome.warnings = prepared.warnings;
    if (!prepared.status.ok()) {
        outcome.status = prepared.status;
        return outcome;
    }
    outcome.exports = prepared.exports;

    FileHashes hashes(exports.library);
    std::set<std::string> seen;
    for (const LibraryExport& e : outcome.exports) addTexturesOf(e.folder / pathFromUtf8(e.materialsFile), hashes, seen, outcome.textures);

    // The building's own entries: library materials get their reference, and every entry its texture hashes.
    if (!request.materialsFile.empty()) {
        Json doc = readJsonFile(request.materialsFile);
        if (doc.is_object() && doc.contains("materials") && doc["materials"].is_array()) {
            std::map<std::string, std::string> keys;
            for (const LibraryExport& e : outcome.exports) {
                if (e.kind == LibraryEntryKind::Material) keys[e.id] = e.key;
            }
            const fs::path folder = request.materialsFile.parent_path();
            for (Json& entry : doc["materials"]) {
                if (!entry.is_object()) continue;
                if (entry.contains("material") && entry["material"].is_string()) {
                    const auto key = keys.find(entry["material"].get<std::string>());
                    if (key != keys.end()) entry["library"] = Json{{"kind", "material"}, {"id", key->first}, {"key", key->second}};
                }
                if (entry.contains("textures") && entry["textures"].is_object()) {
                    Json found = Json::object();
                    for (const auto& [role, file] : entry["textures"].items()) {
                        if (!file.is_string()) continue;
                        const std::string hash = hashes.hash(folder / pathFromUtf8(file.get<std::string>()));
                        if (!hash.empty()) found[role] = hash;
                    }
                    if (!found.empty()) entry["texture_hashes"] = std::move(found);
                }
            }
            const std::string text = doc.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
            if (const Status written = fileio::writeAtomic(request.materialsFile, text); !written.ok()) {
                outcome.status = written;
                hashes.save();
                return outcome;
            }
            // The export recorded this file before the references went in. Without its new stamp in the prints, the
            // next send would find the file changed and export the building again.
            const fs::path name = request.materialsFile.lexically_relative(request.sourceFolder);
            if (!name.empty() && *name.begin() != fs::path("..")) refreshExportPrintFile(request.sourceFolder, name.generic_string());
        }
        addTexturesOf(request.materialsFile, hashes, seen, outcome.textures);
    }
    hashes.save();
    if (outcome.exports.empty() && outcome.textures.empty()) return outcome;
    outcome.manifestName = request.stem + std::string(kLibraryManifestSuffix);
    const std::string text = libraryManifestToJson(outcome.exports, outcome.textures).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    outcome.status = fileio::writeAtomic(request.sourceFolder / pathFromUtf8(outcome.manifestName), text);
    if (!outcome.status.ok()) outcome.manifestName.clear();
    return outcome;
}

// Removes the cached exports nothing can use any more.
LibraryCacheClean cleanLibraryCache(const LibraryPaths& library, const ExportShaping& shaping, const ExportBudget& budget, bool dryRun)
{
    return cleanLibraryCache(library, std::vector<ExportShaping>{shaping}, budget, dryRun);
}

// Removes the cached exports that fit none of the shapings.
LibraryCacheClean cleanLibraryCache(const LibraryPaths& library, const std::vector<ExportShaping>& shapings, const ExportBudget& budget,
                                    bool dryRun)
{
    LibraryCacheClean out;
    FileHashes hashes(library);
    std::error_code ec;
    for (const fs::path& link : subFolders(cacheRoot(library))) {
        for (const LibraryEntryKind kind : {LibraryEntryKind::Asset, LibraryEntryKind::Material}) {
            const fs::path group = link / pathFromUtf8(kind == LibraryEntryKind::Asset ? kAssetsCacheFolder : kMaterialsCacheFolder);
            for (const fs::path& item : subFolders(group)) {
                for (const fs::path& folder : subFolders(item)) {
                    const std::string name = pathToUtf8(folder.filename());
                    bool stale = name.rfind(kMakingPrefix, 0) == 0;
                    if (!stale) {
                        const Json done = readJsonFile(folder / pathFromUtf8(kDoneFileName));
                        if (!done.is_object()) {
                            stale = true;
                        } else {
                            stale = true;
                            for (const ExportShaping& shaping : shapings) {
                                const LibraryKey key = keyWith(hashes, library, kind, pathToUtf8(item.filename()), variantOfDone(done), shaping, budget);
                                if (key.status.ok() && key.key == name) {
                                    stale = false;
                                    break;
                                }
                            }
                        }
                    }
                    if (!stale) {
                        ++out.kept;
                        continue;
                    }
                    out.bytes += folderBytes(folder);
                    out.folders.push_back(pathToUtf8(folder));
                    ++out.removed;
                    if (!dryRun) fs::remove_all(folder, ec);
                }
                if (!dryRun) fs::remove(item, ec);
            }
        }
    }
    hashes.save();
    return out;
}

}
