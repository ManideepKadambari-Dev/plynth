#include "plynth/core/native/LibraryGlb.h"

#include "../FileIo.h"
#include "../Fnv.h"
#include "AssetHulls.h"
#include "ConvertSupport.h"
#include "GlbInternal.h"
#include "steps/GlbPictures.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialInfo.h"
#include "plynth/core/catalog/MaterialMaps.h"
#include "plynth/core/native/AssetOptimize.h"
#include "plynth/core/native/MixedGlow.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <fstream>
#include "UvFix.h"
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The converters, by id.
std::vector<std::unique_ptr<AssetGlbConverter>>& converters()
{
    static std::vector<std::unique_ptr<AssetGlbConverter>> list;
    return list;
}

std::mutex& convertersMutex()
{
    static std::mutex m;
    return m;
}

// The PC's free memory, or 0 when it is not known.
long long freeMemoryBytes()
{
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) return static_cast<long long>(status.ullAvailPhys);
#endif
    return 0;
}

// The lower case extension of a path.
std::string extensionOf(const fs::path& path)
{
    return glbi::lowerExtension(path);
}

// The pixels of a picture and whether it has 16 bits a channel.
struct PictureSize {
    long long pixels = 0;
    bool deep = false;
};

// Reads the size of a PNG or JPEG file from its header. Zero pixels for any other file.
PictureSize pictureSizeOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::array<unsigned char, 26> head{};
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    if (in.gcount() < static_cast<std::streamsize>(head.size())) return {};
    const auto number = [](const unsigned char* at, int count) {
        long long value = 0;
        for (int i = 0; i < count; ++i) value = value * 256 + at[i];
        return value;
    };
    if (head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') {
        return {number(head.data() + 16, 4) * number(head.data() + 20, 4), head[24] > 8};
    }
    if (head[0] != 0xFF || head[1] != 0xD8) return {};
    in.seekg(2);
    std::array<unsigned char, 9> block{};
    while (in.read(reinterpret_cast<char*>(block.data()), 4) && block[0] == 0xFF) {
        const unsigned char marker = block[1];
        const long long length = number(block.data() + 2, 2);
        if (length < 2) return {};
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            if (!in.read(reinterpret_cast<char*>(block.data()) + 4, 5)) return {};
            return {number(block.data() + 5, 2) * number(block.data() + 7, 2), false};
        }
        in.seekg(length - 2, std::ios::cur);
    }
    return {};
}

// The asset folder of an id.
fs::path itemFolder(const LibraryPaths& library, std::string_view id)
{
    return library.assetItems / pathFromUtf8(id);
}

// The file an asset is converted from: asset.blend, else a file in source/, else a file beside it that a converter takes.
fs::path findSource(const fs::path& item)
{
    std::error_code ec;
    const fs::path blend = item / pathFromUtf8(kAssetBlendFileName);
    if (fs::is_regular_file(blend, ec)) return blend;
    const auto pick = [&](const fs::path& folder) -> fs::path {
        std::vector<fs::path> files;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string name = pathToUtf8(it->path().filename());
            if (name == kAssetGlbFileName || name == kLighterGlbFileName || name == kAssetThumbFileName) continue;
            if (findAssetGlbConverter(it->path()) != nullptr) files.push_back(it->path());
        }
        std::sort(files.begin(), files.end());
        return files.empty() ? fs::path() : files.front();
    };
    if (fs::is_directory(item / "source", ec)) {
        if (const fs::path found = pick(item / "source"); !found.empty()) return found;
    }
    return pick(item);
}

}

bool registerAssetGlbConverter(std::unique_ptr<AssetGlbConverter> converter)
{
    if (!converter) return false;
    const std::string id(converter->id());
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    std::lock_guard<std::mutex> lock(convertersMutex());
    for (const auto& existing : converters()) {
        if (existing->id() == converter->id()) return false;
    }
    converters().push_back(std::move(converter));
    return true;
}

AssetGlbConverterRegistrar::AssetGlbConverterRegistrar(std::unique_ptr<AssetGlbConverter> converter)
{
    registerAssetGlbConverter(std::move(converter));
}

const AssetGlbConverter* findAssetGlbConverter(const fs::path& source)
{
    const std::string ext = extensionOf(source);
    std::lock_guard<std::mutex> lock(convertersMutex());
    for (const auto& c : converters()) {
        for (const std::string& e : c->extensions()) {
            if (e == ext) return c.get();
        }
    }
    return nullptr;
}

Json assetGlbManifestToJson(const AssetGlbManifest& m)
{
    Json json = Json::object();
    json["format"] = std::string(kAssetGlbFormat);
    json["version"] = kAssetGlbVersion;
    json["converter_version"] = m.converterVersion;
    json["converter"] = m.converter;
    json["source_file"] = m.sourceFile;
    json["source_hash"] = m.sourceHash;
    json["key"] = m.key;
    Json meshes = Json::array();
    for (const AssetGlbMesh& mesh : m.meshes) {
        meshes.push_back(Json{{"name", mesh.name},
                              {"triangles", mesh.triangles},
                              {"vertices", mesh.vertices},
                              {"translucent", mesh.translucent},
                              {"slots", mesh.slots},
                              {"hash", mesh.hash}});
    }
    json["meshes"] = std::move(meshes);
    Json textures = Json::array();
    for (const LibraryTexture& t : m.textures) {
        textures.push_back(Json{{"hash", t.hash},
                                {"file", pathToUtf8(t.file)},
                                {"role", t.role},
                                {"colour_space", t.colourSpace},
                                {"bits", t.bits},
                                {"width", t.width},
                                {"height", t.height}});
    }
    json["textures"] = std::move(textures);
    json["bounds"] = Json{{"min", Json::array({m.boundsMin.x, m.boundsMin.y, m.boundsMin.z})},
                          {"max", Json::array({m.boundsMax.x, m.boundsMax.y, m.boundsMax.z})}};
    return json;
}

AssetGlbManifestRead readAssetGlbManifest(const fs::path& assetFolder)
{
    AssetGlbManifestRead result;
    const fs::path file = assetFolder / pathFromUtf8(kAssetGlbManifestName);
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        std::error_code ec;
        result.status = fail(fs::exists(file, ec) ? ErrorCode::CannotRead : ErrorCode::NotFound, "The file " + pathToUtf8(file) + " could not be read.");
        return result;
    }
    std::ostringstream text;
    text << in.rdbuf();
    const Json json = Json::parse(text.str(), nullptr, false);
    const auto bad = [&](const std::string& where) {
        result.status = fail(ErrorCode::BadFile, "The manifest " + pathToUtf8(file) + " breaks the form at " + where + ".", where);
        return result;
    };
    if (!json.is_object() || json.value("format", std::string()) != kAssetGlbFormat) return bad("/format");
    if (!json.contains("version") || !json["version"].is_number_integer()) return bad("/version");
    if (json["version"].get<int>() > kAssetGlbVersion) {
        result.status = fail(ErrorCode::UnsupportedVersion, "The manifest " + pathToUtf8(file) + " was written by a newer Plynth.");
        return result;
    }
    try {
        AssetGlbManifest& m = result.manifest;
        m.converterVersion = json.at("converter_version").get<int>();
        m.converter = json.at("converter").get<std::string>();
        m.sourceFile = json.at("source_file").get<std::string>();
        m.sourceHash = json.at("source_hash").get<std::string>();
        m.key = json.at("key").get<std::string>();
        for (const Json& e : json.at("meshes")) {
            AssetGlbMesh mesh;
            mesh.name = e.at("name").get<std::string>();
            mesh.triangles = e.at("triangles").get<long long>();
            mesh.vertices = e.at("vertices").get<long long>();
            mesh.translucent = e.at("translucent").get<bool>();
            mesh.slots = e.at("slots").get<std::vector<std::string>>();
            mesh.hash = e.at("hash").get<std::string>();
            m.meshes.push_back(std::move(mesh));
        }
        for (const Json& e : json.at("textures")) {
            LibraryTexture t;
            t.hash = e.at("hash").get<std::string>();
            t.file = pathFromUtf8(e.at("file").get<std::string>());
            t.role = e.at("role").get<std::string>();
            t.colourSpace = e.at("colour_space").get<std::string>();
            t.bits = e.at("bits").get<int>();
            t.width = e.at("width").get<int>();
            t.height = e.at("height").get<int>();
            m.textures.push_back(std::move(t));
        }
        const Json& b = json.at("bounds");
        m.boundsMin = Vec3{b.at("min").at(0).get<double>(), b.at("min").at(1).get<double>(), b.at("min").at(2).get<double>()};
        m.boundsMax = Vec3{b.at("max").at(0).get<double>(), b.at("max").at(1).get<double>(), b.at("max").at(2).get<double>()};
    } catch (const nlohmann::json::exception&) {
        return bad("");
    }
    return result;
}

Status writeAssetGlbManifest(const fs::path& assetFolder, const AssetGlbManifest& manifest)
{
    const std::string text = assetGlbManifestToJson(manifest).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    const fs::path file = assetFolder / pathFromUtf8(kAssetGlbManifestName);
    if (const Status written = fileio::writeAtomic(file, text); !written.ok()) {
        return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    }
    return {};
}

AssetGlbState assetGlbState(const LibraryPaths& library, std::string_view assetId)
{
    const fs::path item = itemFolder(library, assetId);
    const fs::path glb = item / pathFromUtf8(kAssetGlbFileName);
    std::error_code ec;
    if (!fs::is_regular_file(glb, ec)) return AssetGlbState::Missing;
    const AssetGlbManifestRead manifest = readAssetGlbManifest(item);
    if (!manifest.status.ok() || manifest.manifest.converterVersion != kAssetGlbConverterVersion) return AssetGlbState::Stale;
    const fs::path source = findSource(item);
    if (!source.empty()) {
        const auto glbTime = fs::last_write_time(glb, ec);
        const auto sourceTime = fs::last_write_time(source, ec);
        if (!ec && sourceTime > glbTime) return AssetGlbState::Stale;
    }
    return AssetGlbState::Current;
}

namespace convert {

std::string fileHash16(const fs::path& file)
{
    const FileHash hash = sha256OfFile(file);
    if (!hash.status.ok() || hash.sha256.size() < 16) return {};
    return hash.sha256.substr(0, 16);
}

std::string contentKey(const fs::path& assetFolder)
{
    std::string text = "glb=" + fileHash16(assetFolder / pathFromUtf8(kAssetGlbFileName));
    std::vector<std::string> files;
    std::error_code ec;
    const fs::path textures = assetFolder / "textures";
    for (fs::recursive_directory_iterator it(textures, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        files.push_back(pathToUtf8(it->path().lexically_relative(assetFolder)));
    }
    std::sort(files.begin(), files.end());
    for (const std::string& name : files) text += "|" + name + "=" + fileHash16(assetFolder / pathFromUtf8(name));
    return glbi::hex16(detail::fnv1a(text));
}

std::vector<Float3> smoothNormals(const std::vector<Float3>& positions, const std::vector<std::uint32_t>& indices)
{
    std::vector<double> sum(positions.size() * 3, 0.0);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const Float3& a = positions[indices[i]];
        const Float3& b = positions[indices[i + 1]];
        const Float3& c = positions[indices[i + 2]];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        for (std::size_t k = 0; k < 3; ++k) {
            sum[indices[i + k] * 3 + 0] += nx;
            sum[indices[i + k] * 3 + 1] += ny;
            sum[indices[i + k] * 3 + 2] += nz;
        }
    }
    std::vector<Float3> out(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        double len = std::sqrt(sum[i * 3] * sum[i * 3] + sum[i * 3 + 1] * sum[i * 3 + 1] + sum[i * 3 + 2] * sum[i * 3 + 2]);
        if (len == 0.0) len = 1.0;
        out[i] = Float3{static_cast<float>(sum[i * 3] / len), static_cast<float>(sum[i * 3 + 1] / len), static_cast<float>(sum[i * 3 + 2] / len)};
    }
    return out;
}

void addPart(NativeScene& scene, NativeMesh mesh, const std::string& name)
{
    setMeshHash(mesh);
    NativeInstance inst;
    inst.mesh = addSceneMesh(scene, std::move(mesh));
    inst.object = name;
    inst.kind = "item";
    inst.group = "props";
    scene.instances.push_back(std::move(inst));
}

std::string partName(const std::string& text)
{
    std::string out;
    for (const char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : ch;
        const bool lowerPlain = (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9');
        if (plain || lowerPlain) {
            out.push_back(lower);
        } else if (!out.empty() && out.back() != '_') {
            out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty()) return "part";
    if (out[0] >= '0' && out[0] <= '9') out = "p_" + out;
    return out;
}

void centreOnBottom(NativeScene& scene)
{
    double lo[3] = {1e300, 1e300, 1e300};
    double hi[3] = {-1e300, -1e300, -1e300};
    for (const NativeInstance& inst : scene.instances) {
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        for (int corner = 0; corner < 8; ++corner) {
            const auto p = glbi::transformPoint(inst.transform, (corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x,
                                                (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y,
                                                (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z);
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], p[k]);
                hi[k] = std::max(hi[k], p[k]);
            }
        }
    }
    if (scene.instances.empty()) return;
    const double dx = -(lo[0] + hi[0]) / 2.0;
    const double dy = -(lo[1] + hi[1]) / 2.0;
    const double dz = -lo[2];
    for (NativeInstance& inst : scene.instances) {
        inst.transform[12] += dx;
        inst.transform[13] += dy;
        inst.transform[14] += dz;
    }
}

Status writeAssetScene(NativeScene& scene, const fs::path& outputFolder)
{
    const fs::path textures = outputFolder / "textures";
    std::error_code ec;
    std::map<std::string, fs::path> byHash;
    std::set<std::string> used;
    for (NativeMaterial& m : scene.materials) {
        for (LibraryTexture& t : m.textures) {
            if (t.file.empty()) continue;
            if (t.hash.empty()) t.hash = fileHash16(t.file);
            if (const auto found = byHash.find(t.hash); found != byHash.end() && !t.hash.empty()) {
                t.file = found->second;
                continue;
            }
            fs::create_directories(textures, ec);
            std::string name = pathToUtf8(t.file.filename());
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (used.count(lower) != 0) name = t.hash + "_" + name;
            used.insert(name);
            const fs::path target = textures / pathFromUtf8(name);
            fs::copy_file(t.file, target, fs::copy_options::overwrite_existing, ec);
            if (ec) return fail(ErrorCode::CannotWrite, "The texture " + pathToUtf8(t.file) + " could not be copied.");
            t.file = target;
            if (!t.hash.empty()) byHash[t.hash] = target;
        }
        m.hash = glbi::materialHashOf(m);
    }
    GlbWriteOptions options;
    options.embedTextures = false;
    options.extras = true;
    return writeGlb(scene, outputFolder / pathFromUtf8(kAssetGlbFileName), options);
}

Status repairUvs(const fs::path& outputFolder)
{
    const fs::path file = outputFolder / pathFromUtf8(kAssetGlbFileName);
    GlbRead read = readGlb(file);
    if (!read.status.ok()) return read.status;
    long long changed = 0;
    for (NativeMesh& mesh : read.scene.meshes) {
        if (nativeuv::fixMeshUvs(mesh) > 0) {
            ++changed;
            setMeshHash(mesh);
        }
    }
    if (changed == 0) return {};
    GlbWriteOptions options;
    options.embedTextures = false;
    options.extras = true;
    return writeGlb(read.scene, file, options);
}

Status describeOutput(const fs::path& outputFolder, AssetGlbManifest& manifest)
{
    const GlbRead read = readGlb(outputFolder / pathFromUtf8(kAssetGlbFileName));
    if (!read.status.ok()) return read.status;
    const NativeScene& scene = read.scene;
    if (scene.instances.empty()) return fail(ErrorCode::BadFile, "The converted file has no geometry.");
    manifest.meshes.clear();
    manifest.textures.clear();
    double lo[3] = {1e300, 1e300, 1e300};
    double hi[3] = {-1e300, -1e300, -1e300};
    for (const NativeInstance& inst : scene.instances) {
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        AssetGlbMesh m;
        m.name = inst.object;
        m.triangles = meshTriangles(mesh);
        m.vertices = static_cast<long long>(mesh.positions.size());
        m.translucent = mesh.translucent;
        m.slots = meshSlotNames(mesh);
        m.hash = mesh.hash;
        manifest.meshes.push_back(std::move(m));
        for (int corner = 0; corner < 8; ++corner) {
            const auto p = glbi::transformPoint(inst.transform, (corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x,
                                                (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y,
                                                (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z);
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], p[k]);
                hi[k] = std::max(hi[k], p[k]);
            }
        }
    }
    std::set<std::string> seen;
    for (const NativeMaterial& m : scene.materials) {
        for (const LibraryTexture& t : m.textures) {
            if (!seen.insert(pathToUtf8(t.file) + "|" + t.role).second) continue;
            LibraryTexture copy = t;
            copy.file = t.file.lexically_relative(outputFolder.lexically_normal());
            if (copy.file.empty()) copy.file = t.file;
            if (copy.hash.empty()) copy.hash = fileHash16(t.file);
            manifest.textures.push_back(std::move(copy));
        }
    }
    manifest.boundsMin = Vec3{lo[0], lo[1], lo[2]};
    manifest.boundsMax = Vec3{hi[0], hi[1], hi[2]};
    return {};
}

}

AssetConvertOutcome convertAssetToGlb(const LibraryPaths& library, std::string_view assetId, const std::optional<BlenderInstall>& blender,
                                      std::stop_token stop)
{
    AssetConvertOutcome out;
    const fs::path item = itemFolder(library, assetId);
    std::error_code ec;
    if (!fs::is_directory(item, ec)) {
        out.status = fail(ErrorCode::NotFound, "The library has no asset " + std::string(assetId) + ".");
        return out;
    }
    const fs::path source = findSource(item);
    if (source.empty()) {
        out.status = fail(ErrorCode::NotFound, "The asset " + std::string(assetId) + " has no source file to convert.");
        return out;
    }
    const AssetGlbConverter* converter = findAssetGlbConverter(source);
    if (!converter) {
        out.status = fail(ErrorCode::InvalidValue, "There is no converter for " + pathToUtf8(source.filename()) + ".");
        return out;
    }
    if (converter->needsBlender() && !(blender && blender->usable())) {
        out.status = fail(ErrorCode::BlenderNotFound,
                          "The asset " + std::string(assetId) + " is a Blender file and has not been converted (asset_not_converted). Set up Blender to convert it once.");
        return out;
    }
    const fs::path temp = library.assetStaging / pathFromUtf8(".glb-" + std::string(assetId));
    fs::remove_all(temp, ec);
    fs::create_directories(temp, ec);
    if (ec) {
        out.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(temp) + " could not be made.");
        return out;
    }
    AssetConvertInput input;
    input.library = library;
    input.assetId = std::string(assetId);
    input.source = source;
    input.outputFolder = temp;
    input.blender = blender;
    out = converter->convert(input, stop);
    const auto giveUp = [&](Status status) {
        fs::remove_all(temp, ec);
        out.status = std::move(status);
        return out;
    };
    if (!out.status.ok()) return giveUp(out.status);
    if (stop.stop_requested()) return giveUp(fail(ErrorCode::Cancelled, "The conversion was stopped."));
    AssetGlbManifest manifest;
    manifest.converterVersion = kAssetGlbConverterVersion;
    manifest.converter = std::string(converter->id());
    manifest.sourceFile = pathToUtf8(source.lexically_relative(item));
    manifest.sourceHash = convert::fileHash16(source);
    if (manifest.sourceHash.empty()) manifest.sourceHash = std::string(16, '0');
    if (const Status repaired = convert::repairUvs(temp); !repaired.ok()) return giveUp(repaired);
    if (const Status described = convert::describeOutput(temp, manifest); !described.ok()) return giveUp(described);

    // Place the result: the textures first, then the GLB, then the manifest.
    const fs::path glbTarget = item / pathFromUtf8(kAssetGlbFileName);
    if (fs::is_directory(temp / "textures", ec)) {
        for (fs::recursive_directory_iterator it(temp / "textures", ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const fs::path target = item / it->path().lexically_relative(temp);
            std::error_code copyError;
            fs::create_directories(target.parent_path(), copyError);
            fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, copyError);
            if (copyError) return giveUp(fail(ErrorCode::CannotWrite, "The texture " + pathToUtf8(target) + " could not be written."));
        }
    }
    fs::remove(glbTarget, ec);
    fs::rename(temp / pathFromUtf8(kAssetGlbFileName), glbTarget, ec);
    if (ec) {
        std::error_code copyError;
        fs::copy_file(temp / pathFromUtf8(kAssetGlbFileName), glbTarget, fs::copy_options::overwrite_existing, copyError);
        if (copyError) return giveUp(fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(glbTarget) + " could not be written."));
    }
    manifest.key = convert::contentKey(item);
    if (const Status written = writeAssetGlbManifest(item, manifest); !written.ok()) return giveUp(written);
    const GlbRead check = readGlb(glbTarget);
    if (!check.status.ok()) return giveUp(check.status);
    fs::remove_all(temp, ec);
    out.manifest = std::move(manifest);
    out.status = {};
    return out;
}

int blenderConversionsAtOnce(long long freeMemoryBytes, unsigned cores)
{
    constexpr long long kMemoryEach = 4LL * 1024 * 1024 * 1024;
    const long long fits = std::min<long long>(freeMemoryBytes / kMemoryEach, cores / 4);
    return static_cast<int>(std::clamp<long long>(fits, 1, 6));
}

long long blenderConversionMemory(const fs::path& assetFolder)
{
    // Measured on 20 library assets: the textures decide, and a picture of 16 bits takes twice as much.
    constexpr long long kBase = 4LL * 1024 * 1024 * 1024;
    constexpr long long kPerPixel = 10;
    constexpr long long kPerDeepPixel = 20;
    long long bytes = kBase;
    std::error_code ec;
    fs::path folder = assetFolder / pathFromUtf8(kAssetMapsFolder);
    if (!fs::is_directory(folder, ec)) folder = assetFolder / "textures";
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (!it->is_regular_file(entry)) continue;
        const PictureSize size = pictureSizeOf(it->path());
        bytes += size.pixels * (size.deep ? kPerDeepPixel : kPerPixel);
    }
    return bytes;
}

std::optional<std::size_t> nextBlenderConversion(const std::vector<long long>& waiting, long long usedBytes, int running,
                                                 long long freeMemoryBytes)
{
    if (waiting.empty()) return std::nullopt;
    if (running == 0) return 0;
    for (std::size_t i = 0; i < waiting.size(); ++i) {
        if (usedBytes + waiting[i] <= freeMemoryBytes) return i;
    }
    return std::nullopt;
}

std::vector<AssetConvertOutcome> convertAssetsToGlb(const LibraryPaths& library, const std::vector<std::string>& ids,
                                                    const std::optional<BlenderInstall>& blender,
                                                    const std::function<void(int done, int total)>& onProgress, std::stop_token stop)
{
    std::vector<AssetConvertOutcome> out(ids.size());
    std::vector<std::size_t> withBlender;
    std::vector<std::size_t> without;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        out[i].status = fail(ErrorCode::Cancelled, "The conversion was stopped.");
        const AssetGlbConverter* converter = findAssetGlbConverter(findSource(itemFolder(library, ids[i])));
        (converter && converter->needsBlender() ? withBlender : without).push_back(i);
    }
    std::mutex lock;
    int done = 0;
    const auto convert = [&](std::size_t i) {
        AssetConvertOutcome made = convertAssetToGlb(library, ids[i], blender, stop);
        const std::lock_guard<std::mutex> guard(lock);
        out[i] = std::move(made);
        ++done;
        if (onProgress) onProgress(done, static_cast<int>(ids.size()));
    };
    std::atomic<std::size_t> nextWithout{0};
    const auto workWithout = [&] {
        while (!stop.stop_requested()) {
            const std::size_t at = nextWithout.fetch_add(1);
            if (at >= without.size()) return;
            convert(without[at]);
        }
    };
    const long long freeMemory = freeMemoryBytes();
    std::vector<long long> needs;
    for (const std::size_t i : withBlender) needs.push_back(blenderConversionMemory(itemFolder(library, ids[i])));
    std::mutex turnLock;
    std::condition_variable turn;
    long long used = 0;
    int running = 0;
    const auto workWithBlender = [&] {
        while (true) {
            std::size_t i = 0;
            long long need = 0;
            {
                std::unique_lock<std::mutex> guard(turnLock);
                std::optional<std::size_t> at;
                turn.wait(guard, [&] {
                    at = nextBlenderConversion(needs, used, running, freeMemory);
                    return at || needs.empty() || stop.stop_requested();
                });
                if (!at || stop.stop_requested()) return;
                i = withBlender[*at];
                need = needs[*at];
                withBlender.erase(withBlender.begin() + static_cast<std::ptrdiff_t>(*at));
                needs.erase(needs.begin() + static_cast<std::ptrdiff_t>(*at));
                used += need;
                ++running;
            }
            convert(i);
            {
                const std::lock_guard<std::mutex> guard(turnLock);
                used -= need;
                --running;
            }
            turn.notify_all();
        }
    };
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> threads;
    const std::size_t blenders = std::min<std::size_t>(withBlender.size(), static_cast<std::size_t>(blenderConversionsAtOnce(freeMemory, cores)));
    for (std::size_t t = 0; t < blenders; ++t) threads.emplace_back(workWithBlender);
    const std::size_t others = std::min<std::size_t>(without.size(), cores);
    for (std::size_t t = 0; t < others; ++t) threads.emplace_back(workWithout);
    for (std::thread& t : threads) t.join();
    return out;
}

LibraryConvertOutcome convertLibraryToGlb(const LibraryPaths& library, const std::optional<BlenderInstall>& blender,
                                          const std::function<void(int done, int total)>& onProgress, std::stop_token stop)
{
    LibraryConvertOutcome out;
    std::vector<std::string> todo;
    std::error_code ec;
    for (fs::directory_iterator it(library.assetItems, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        const std::string id = pathToUtf8(it->path().filename());
        if (assetGlbState(library, id) == AssetGlbState::Current) {
            ++out.current;
        } else {
            todo.push_back(id);
        }
    }
    std::sort(todo.begin(), todo.end());
    const int total = static_cast<int>(todo.size()) + out.current;
    if (onProgress) onProgress(out.current, total);
    const std::vector<AssetConvertOutcome> made = convertAssetsToGlb(
        library, todo, blender,
        [&](int done, int) {
            if (onProgress) onProgress(out.current + done, total);
        },
        stop);
    for (std::size_t i = 0; i < made.size(); ++i) {
        if (made[i].status.ok()) ++out.converted;
        else if (made[i].status.code != ErrorCode::Cancelled) out.failed.emplace_back(todo[i], made[i].status.message);
    }
    std::sort(out.failed.begin(), out.failed.end());
    if (stop.stop_requested()) out.status = fail(ErrorCode::Cancelled, "The conversion was stopped.");
    return out;
}

namespace {

// A library texture for a map file of a library material.
LibraryTexture mapTexture(const fs::path& file, const std::string& role)
{
    LibraryTexture t;
    t.file = file;
    t.role = role;
    t.colourSpace = (role == "base_color" || role == "emission" || role == "specular_tint" || role == "sheen_tint") ? "srgb" : "linear";
    t.hash = convert::fileHash16(file);
    const glbi::ImageFacts facts = glbi::imageFactsOf(file);
    t.width = facts.width;
    t.height = facts.height;
    t.bits = facts.bits;
    return t;
}

// A name without the number Blender adds to a repeated name, such as ".001".
std::string withoutNumber(const std::string& name)
{
    if (name.size() < 5 || name[name.size() - 4] != '.') return name;
    for (std::size_t i = name.size() - 3; i < name.size(); ++i) {
        if (name[i] < '0' || name[i] > '9') return name;
    }
    return name.substr(0, name.size() - 4);
}

// The slot of the variant that names a slot of the asset: the slot's own name, else its name without its number, for a
// choice saved before names kept their number. Empty when the variant leaves the slot alone.
std::string chosenSlot(const LibraryAssetVariant& variant, const std::string& slot)
{
    const auto listed = [&](const std::string& name) {
        return std::any_of(variant.materials.begin(), variant.materials.end(), [&](const auto& pair) { return pair.first == name; });
    };
    if (listed(slot)) return slot;
    const std::string plain = withoutNumber(slot);
    return listed(plain) ? plain : std::string();
}

// A library material as a surface of the building shows it: every map of its folder, seen through as its opacity map says and
// glowing with its own picture when it has one.
NativeMaterial libraryLook(const fs::path& folder, const std::string& materialId, const MaterialInfo& info)
{
    NativeMaterial m;
    m.key = "library:" + materialId;
    m.slot = m.key;
    m.library = materialId;
    m.roughness = 1.0f;
    m.metallic = 0.0f;
    m.tileSize = info.tileSize.width;
    const auto add = [&](MapChannel channel) {
        const MaterialMap& map = materialMap(info.maps, channel);
        if (map.origin == MapOrigin::None || map.file.empty()) return false;
        m.textures.push_back(mapTexture(folder / pathFromUtf8(map.file), std::string(mapChannelName(channel))));
        return true;
    };
    for (const MapChannel channel : allMapChannels()) add(channel);
    for (const MapChannel channel : extraMapChannels()) {
        if (add(channel) && channel == MapChannel::Emission) {
            m.emission = {1.0f, 1.0f, 1.0f};
            m.emissionStrength = static_cast<float>(info.maps.surface.emissionStrength);
        }
    }
    const bool glass = info.materialClass == MaterialClass::Glass || materialMap(info.maps, MapChannel::Transmission).origin != MapOrigin::None;
    nativeglb::setLibraryOpacity(m, glass);
    // A cut-out on an asset is a thin card seen from both sides.
    m.doubleSided = m.alpha == NativeAlpha::Mask;
    m.hash = glbi::materialHashOf(m);
    return m;
}

}

GlbRead readLibraryAsset(const LibraryPaths& library, std::string_view assetId, const LibraryAssetVariant& variant)
{
    const fs::path item = itemFolder(library, assetId);
    const fs::path glb = item / pathFromUtf8(kAssetGlbFileName);
    std::error_code ec;
    if (!fs::is_regular_file(glb, ec)) {
        GlbRead missing;
        missing.status = fail(ErrorCode::NotFound, "The asset " + std::string(assetId) + " is not converted to GLB yet (asset_not_converted).");
        return missing;
    }
    // The manifest keeps each texture's hash from the conversion, so the files are not hashed again on every read.
    std::map<std::string, std::string> knownHashes;
    const AssetGlbManifestRead manifest = readAssetGlbManifest(item);
    if (manifest.status.ok()) {
        for (const LibraryTexture& t : manifest.manifest.textures) {
            if (!t.hash.empty()) knownHashes[pathToUtf8((item / t.file).lexically_normal())] = t.hash;
        }
    }
    GlbReadOptions readOptions;
    readOptions.textureHashes = &knownHashes;
    GlbRead read = readGlb(assetGlbInUse(item), readOptions);
    if (!read.status.ok()) return read;
    NativeScene& scene = read.scene;
    dropMixedGlow(item, scene);
    const std::set<std::string> hidden(variant.hiddenParts.begin(), variant.hiddenParts.end());
    if (!hidden.empty()) {
        scene.instances.erase(std::remove_if(scene.instances.begin(), scene.instances.end(),
                                             [&](const NativeInstance& i) { return hidden.count(i.object) != 0; }),
                              scene.instances.end());
        convert::dropOwnShapes(scene);
    }
    for (const auto& [slotName, materialId] : variant.materials) {
        const fs::path folder = library.materialItems / pathFromUtf8(materialId);
        const MaterialInfoRead info = readMaterialInfo(folder / pathFromUtf8(kMaterialInfoFileName), materialId);
        if (!info.status.ok()) {
            read.status = info.status;
            read.scene = NativeScene{};
            return read;
        }
        const std::string key = "library:" + materialId;
        if (std::none_of(scene.materials.begin(), scene.materials.end(), [&](const NativeMaterial& m) { return m.key == key; })) {
            scene.materials.push_back(libraryLook(folder, materialId, info.info));
        }
        for (NativeInstance& inst : scene.instances) {
            const NativeMesh& mesh = scene.meshes[inst.mesh];
            for (std::size_t j = 0; j < mesh.submeshes.size(); ++j) {
                if (chosenSlot(variant, mesh.submeshes[j].slot) != slotName) continue;
                if (inst.materials.size() < mesh.submeshes.size()) inst.materials.resize(mesh.submeshes.size());
                inst.materials[j] = key;
            }
        }
    }
    return read;
}

GlbMeshFile libraryMeshFile(const LibraryPaths& library, const NativeMesh& mesh)
{
    const fs::path file = library.root / pathFromUtf8(kLibraryGlbCacheFolder) / (mesh.hash + ".glb");
    std::error_code ec;
    if (fs::is_regular_file(file, ec)) {
        std::uint64_t size = 0;
        GlbMeshFile planned = glbi::planMeshGlb(mesh, size);
        if (planned.status.ok() && fs::file_size(file, ec) == size) return planned;
    }
    return writeMeshGlb(mesh, file);
}

}
