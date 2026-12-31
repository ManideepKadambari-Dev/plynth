#include "plynth/core/native/AssetOptimize.h"

#include "../FileIo.h"
#include "ConvertSupport.h"
#include "LighterGlb.h"

#include "plynth/core/Library.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/native/GlbReader.h"
#include "plynth/core/native/LibraryGlb.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <utility>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr const char* kLighterFormat = "plynth-asset-light";
constexpr int kLighterVersion = 1;

// The size and write time of a file, which say cheaply whether it is still the same.
struct FileStamp {
    long long bytes = 0;
    long long time = 0;

    bool operator==(const FileStamp&) const = default;
};

std::optional<FileStamp> stampOf(const fs::path& file)
{
    std::error_code ec;
    FileStamp stamp;
    stamp.bytes = static_cast<long long>(fs::file_size(file, ec));
    if (ec) return std::nullopt;
    stamp.time = static_cast<long long>(fs::last_write_time(file, ec).time_since_epoch().count());
    if (ec) return std::nullopt;
    return stamp;
}

// What asset-light.json holds.
struct Record {
    bool accepted = false;
    LighterSettings settings;
    FileStamp source;       // asset.glb when the copy was made
    std::string sourceHash; // 16 hex digits
    long long originalTriangles = 0;
    long long triangles = 0;
    long long bytes = 0;    // of asset-light.glb
    std::string hash;       // 16 hex digits of asset-light.glb
    double seconds = 0.0;
    double worstDistanceMm = 0.0;
};

fs::path glbOf(const fs::path& folder) { return folder / pathFromUtf8(std::string(kAssetGlbFileName)); }
fs::path lighterOf(const fs::path& folder) { return folder / kLighterGlbFileName; }
fs::path recordOf(const fs::path& folder) { return folder / kLighterInfoFileName; }

// The text of asset-light.json.
std::string textOf(const Record& r)
{
    Json json = Json::object();
    json["format"] = kLighterFormat;
    json["version"] = kLighterVersion;
    json["accepted"] = r.accepted;
    json["settings"] = Json{{"distance_mm", r.settings.distanceMm}, {"normal_degrees", r.settings.normalDegrees}, {"uv_shift_mm", r.settings.uvShiftMm}};
    json["source"] = Json{{"bytes", r.source.bytes}, {"time", r.source.time}, {"hash", r.sourceHash}, {"triangles", r.originalTriangles}};
    json["copy"] = Json{{"bytes", r.bytes}, {"hash", r.hash}, {"triangles", r.triangles}};
    json["seconds"] = r.seconds;
    json["worst_distance_mm"] = r.worstDistanceMm;
    return json.dump(2) + "\n";
}

std::string readText(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Reads asset-light.json. Nothing when there is none, it is broken, or its copy is not the file it describes.
std::optional<Record> readRecord(const fs::path& folder)
{
    std::error_code ec;
    if (!fs::is_regular_file(recordOf(folder), ec)) return std::nullopt;
    const Json json = Json::parse(readText(recordOf(folder)), nullptr, false);
    if (!json.is_object()) return std::nullopt;
    Record r;
    try {
        if (json.at("format").get<std::string>() != kLighterFormat || json.at("version").get<int>() != kLighterVersion) return std::nullopt;
        r.accepted = json.at("accepted").get<bool>();
        const Json& settings = json.at("settings");
        r.settings.distanceMm = settings.at("distance_mm").get<double>();
        r.settings.normalDegrees = settings.at("normal_degrees").get<double>();
        r.settings.uvShiftMm = settings.at("uv_shift_mm").get<double>();
        const Json& source = json.at("source");
        r.source.bytes = source.at("bytes").get<long long>();
        r.source.time = source.at("time").get<long long>();
        r.sourceHash = source.at("hash").get<std::string>();
        r.originalTriangles = source.at("triangles").get<long long>();
        const Json& copy = json.at("copy");
        r.bytes = copy.at("bytes").get<long long>();
        r.hash = copy.at("hash").get<std::string>();
        r.triangles = copy.at("triangles").get<long long>();
        r.seconds = json.at("seconds").get<double>();
        r.worstDistanceMm = json.at("worst_distance_mm").get<double>();
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
    const std::optional<FileStamp> copy = stampOf(lighterOf(folder));
    if (!copy || copy->bytes != r.bytes) return std::nullopt;
    return r;
}

// The hash of a file, worked out once for each size and write time while the program runs.
std::string rememberedHash(const fs::path& file, const FileStamp& stamp)
{
    static std::mutex mutex;
    static std::map<std::string, std::pair<FileStamp, std::string>> known;
    const std::string name = pathToUtf8(file.lexically_normal());
    {
        const std::lock_guard<std::mutex> lock(mutex);
        const auto found = known.find(name);
        if (found != known.end() && found->second.first == stamp) return found->second.second;
    }
    std::string hash = convert::fileHash16(file);
    const std::lock_guard<std::mutex> lock(mutex);
    if (!hash.empty()) known[name] = {stamp, hash};
    return hash;
}

// True when asset.glb is not the file the copy was made from. A library copied to another place may only have new write
// times, so the contents decide then.
bool isStale(const fs::path& folder, const Record& record)
{
    const std::optional<FileStamp> now = stampOf(glbOf(folder));
    if (!now || now->bytes != record.source.bytes) return true;
    if (now->time == record.source.time) return false;
    return rememberedHash(glbOf(folder), *now) != record.sourceHash;
}

// The record of the copy in use, or nothing when the asset uses its original.
std::optional<Record> acceptedRecord(const fs::path& folder)
{
    std::optional<Record> record = readRecord(folder);
    if (!record || !record->accepted || isStale(folder, *record)) return std::nullopt;
    return record;
}

// The folder of an asset, or why there is none.
Status findFolder(const fs::path& library, const std::string& assetId, fs::path& folder)
{
    if (const Status id = checkCatalogId(assetId); !id.ok()) return id;
    folder = libraryPaths(library).assetItems / pathFromUtf8(assetId);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return fail(ErrorCode::NotFound, "The library has no asset " + assetId + ".");
    return {};
}

// The triangles of the original, as its conversion or its import counted them.
long long originalTriangles(const fs::path& folder, const std::string& assetId)
{
    if (const AssetGlbManifestRead manifest = readAssetGlbManifest(folder); manifest.status.ok()) {
        long long total = 0;
        for (const AssetGlbMesh& mesh : manifest.manifest.meshes) total += mesh.triangles;
        return total;
    }
    const AssetInfoRead info = readAssetInfo(folder / pathFromUtf8(std::string(kAssetInfoFileName)), assetId);
    return info.status.ok() ? info.info.triangles : 0;
}

// Checks the three settings.
Status checkSettings(const LighterSettings& s)
{
    if (!(s.distanceMm >= 0.05 && s.distanceMm <= 2.0)) return fail(ErrorCode::InvalidValue, "The distance must be from 0.05 to 2 millimetres.");
    if (!(s.normalDegrees > 0.0 && s.normalDegrees <= 90.0)) return fail(ErrorCode::InvalidValue, "The shading angle must be more than 0 and at most 90 degrees.");
    if (!(s.uvShiftMm > 0.0 && s.uvShiftMm <= 50.0)) return fail(ErrorCode::InvalidValue, "The texture shift must be more than 0 and at most 50 millimetres.");
    return {};
}

// Reads the new file back as every user of it does and checks that it holds the triangles it should.
Status checkCopy(const std::string& bytes, const fs::path& folder, long long triangles)
{
    // The textures are the ones of the original and are not looked at here.
    std::map<std::string, std::string> hashes;
    if (const AssetGlbManifestRead manifest = readAssetGlbManifest(folder); manifest.status.ok()) {
        for (const LibraryTexture& t : manifest.manifest.textures) hashes[(folder / t.file).lexically_normal().generic_string()] = t.hash;
    }
    GlbReadOptions options;
    options.textureHashes = &hashes;
    const GlbRead read = readGlbFromMemory(std::as_bytes(std::span<const char>(bytes.data(), bytes.size())), folder, options);
    if (!read.status.ok()) return fail(read.status.code, "The lighter copy did not read back: " + read.status.message);
    long long found = 0;
    for (const NativeInstance& instance : read.scene.instances) found += meshTriangles(read.scene.meshes[instance.mesh]);
    if (found != triangles) return fail(ErrorCode::BadFile, "The lighter copy did not read back with all its triangles.");
    return {};
}

// Puts the copy and its record in place. The record goes first and is not accepted, so nothing uses a half made copy.
Status placeCopy(const fs::path& folder, const std::string& bytes, Record record, const std::stop_token& stop)
{
    fs::path temporary;
    if (Status s = fileio::writeTemp(lighterOf(folder), bytes, temporary); !s.ok()) return s;
    std::error_code ec;
    const auto giveUp = [&](Status status) {
        fs::remove(temporary, ec);
        return status;
    };
    record.bytes = static_cast<long long>(bytes.size());
    record.hash = convert::fileHash16(temporary);
    if (record.hash.empty()) return giveUp(fail(ErrorCode::CannotRead, "The lighter copy could not be read back."));
    const std::optional<FileStamp> now = stampOf(glbOf(folder));
    if (!now || !(*now == record.source)) return giveUp(fail(ErrorCode::InvalidValue, "The asset changed while its lighter copy was made. Make the copy again."));
    if (stop.stop_requested()) return giveUp(fail(ErrorCode::Cancelled, "Making the lighter copy was stopped."));

    const bool hadRecord = fs::is_regular_file(recordOf(folder), ec);
    const std::string before = hadRecord ? readText(recordOf(folder)) : std::string();
    if (Status s = fileio::writeAtomic(recordOf(folder), textOf(record)); !s.ok()) return giveUp(s);
    if (Status s = fileio::renameOver(temporary, lighterOf(folder)); !s.ok()) {
        if (hadRecord) fileio::writeAtomic(recordOf(folder), before);
        else fs::remove(recordOf(folder), ec);
        return s;
    }
    return {};
}

}

LighterInfo lighterInfo(const fs::path& library, const std::string& assetId)
{
    LighterInfo info;
    fs::path folder;
    info.status = findFolder(library, assetId, folder);
    if (!info.status.ok()) return info;
    if (const std::optional<FileStamp> original = stampOf(glbOf(folder))) info.originalBytes = original->bytes;
    if (const std::optional<Record> record = readRecord(folder)) {
        const bool stale = isStale(folder, *record);
        info.state = stale ? LighterState::Stale : record->accepted ? LighterState::Accepted : LighterState::Made;
        info.settings = record->settings;
        info.lighterTriangles = record->triangles;
        info.lighterBytes = record->bytes;
        info.seconds = record->seconds;
        info.worstDistanceMm = record->worstDistanceMm;
        if (!stale) info.originalTriangles = record->originalTriangles;
    }
    if (info.originalTriangles == 0) info.originalTriangles = originalTriangles(folder, assetId);
    info.heavy = info.originalTriangles >= kHeavyAssetTriangles;
    return info;
}

LighterInfo makeLighterCopy(const fs::path& library, const std::string& assetId, const LighterSettings& settings,
                            const std::function<void(double)>& progress, std::stop_token stop)
{
    const auto begin = std::chrono::steady_clock::now();
    const auto ended = [&](Status status) {
        LighterInfo info = lighterInfo(library, assetId);
        if (!status.ok()) info.status = std::move(status);
        return info;
    };
    fs::path folder;
    if (Status s = findFolder(library, assetId, folder); !s.ok()) return ended(s);
    if (Status s = checkSettings(settings); !s.ok()) return ended(s);
    const std::optional<FileStamp> source = stampOf(glbOf(folder));
    if (!source) return ended(fail(ErrorCode::NotFound, "The asset " + assetId + " is not converted to GLB yet (asset_not_converted)."));

    Record record;
    record.settings = settings;
    record.source = *source;
    record.sourceHash = rememberedHash(glbOf(folder), *source);
    if (record.sourceHash.empty()) return ended(fail(ErrorCode::CannotRead, "The file asset.glb of " + assetId + " could not be read."));
    if (progress) progress(0.02);
    const std::function<void(double)> inner = progress ? std::function<void(double)>([&progress](double part) { progress(0.02 + 0.9 * part); })
                                                       : std::function<void(double)>();
    lighter::LighterGlb made = lighter::lightenGlb(glbOf(folder), settings, inner, stop);
    if (!made.status.ok()) return ended(made.status);
    if (progress) progress(0.93);
    if (Status s = checkCopy(made.bytes, folder, made.triangles); !s.ok()) return ended(s);
    if (progress) progress(0.97);

    record.originalTriangles = made.originalTriangles;
    record.triangles = made.triangles;
    record.worstDistanceMm = made.worst * 1000.0;
    record.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    if (Status s = placeCopy(folder, made.bytes, record, stop); !s.ok()) return ended(s);
    if (progress) progress(1.0);
    return ended({});
}

Status acceptLighterCopy(const fs::path& library, const std::string& assetId)
{
    fs::path folder;
    if (Status s = findFolder(library, assetId, folder); !s.ok()) return s;
    std::optional<Record> record = readRecord(folder);
    if (!record) return fail(ErrorCode::NotFound, "The asset " + assetId + " has no lighter copy. Make one first.");
    if (isStale(folder, *record)) {
        return fail(ErrorCode::InvalidValue, "The asset " + assetId + " changed after its lighter copy was made. Make the copy again.");
    }
    if (record->accepted) return {};
    record->accepted = true;
    return fileio::writeAtomic(recordOf(folder), textOf(*record));
}

Status useOriginalAsset(const fs::path& library, const std::string& assetId, bool remove)
{
    fs::path folder;
    if (Status s = findFolder(library, assetId, folder); !s.ok()) return s;
    if (remove) {
        // The record goes first: without it nothing uses the copy.
        for (const fs::path& file : {recordOf(folder), lighterOf(folder)}) {
            std::error_code ec;
            fs::remove(file, ec);
            if (ec) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be removed.");
        }
        return {};
    }
    std::optional<Record> record = readRecord(folder);
    if (!record || !record->accepted) return {};
    record->accepted = false;
    return fileio::writeAtomic(recordOf(folder), textOf(*record));
}

fs::path assetGlbInUse(const fs::path& assetFolder)
{
    return acceptedRecord(assetFolder) ? lighterOf(assetFolder) : glbOf(assetFolder);
}

namespace lighter {

std::string hashInUse(const fs::path& assetFolder)
{
    const std::optional<Record> record = acceptedRecord(assetFolder);
    return record ? record->hash : std::string();
}

}

}
