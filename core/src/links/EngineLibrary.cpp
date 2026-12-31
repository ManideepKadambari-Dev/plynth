#include "plynth/core/EngineLibrary.h"
#include "plynth/core/EngineLibrarySend.h"

#include "../FileIo.h"
#include "../Fnv.h"
#include "../catalog/MapExtras.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/BlenderJob.h"
#include "plynth/core/ExportMaterials.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialInfo.h"
#include "plynth/core/native/AssetOptimize.h"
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

// The files that make a library asset look as it does. A converted asset is its asset.glb, or the lighter copy
// accepted in its place, and everything under textures/; one that is not converted yet is its asset.blend and its maps.
std::vector<std::string> assetFiles(const LibraryPaths& library, std::string_view id, const fs::path& item)
{
    std::vector<std::string> names;
    if (assetGlbState(library, id) == AssetGlbState::Current) {
        names = {pathToUtf8(assetGlbInUse(item).filename()), std::string(kAssetInfoFileName)};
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
