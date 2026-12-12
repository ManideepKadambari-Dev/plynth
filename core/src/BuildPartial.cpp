#include "plynth/core/BuildPartial.h"

#include "FileIo.h"

#include "plynth/core/EngineLibrary.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// 64 bit FNV-1a.
std::uint64_t fnv1a(std::string_view data)
{
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : data) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

// Sixteen hex digits of the hash of a text.
std::string hex(std::string_view text)
{
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(fnv1a(text)));
    return out;
}

// The size and last write time of a file as text, or "missing". A library image that changes under the same
// name changes this, so a build made from the old one is not reused.
std::string stamp(const std::string& pathText)
{
    std::error_code ec;
    const fs::path path = pathFromUtf8(pathText);
    const auto size = fs::file_size(path, ec);
    if (ec) return "missing";
    const auto time = fs::last_write_time(path, ec);
    if (ec) return "missing";
    return std::to_string(size) + ":" + std::to_string(time.time_since_epoch().count());
}

// Adds the stamp of every file a path field of a list of library entries names.
void addStamps(std::string& text, const Json& list, const char* pathKey)
{
    if (!list.is_array()) return;
    for (const Json& entry : list) {
        if (!entry.is_object()) continue;
        if (entry.contains(pathKey) && entry[pathKey].is_string()) text += stamp(entry[pathKey].get<std::string>()) + "\n";
        if (!entry.contains("maps") || !entry["maps"].is_object()) continue;
        for (const auto& map : entry["maps"].items()) {
            if (map.value().is_string()) text += stamp(map.value().get<std::string>()) + "\n";
        }
    }
}

// Why the job cannot be built in parts, or an empty text.
std::string unsuitableReason(const Json& params)
{
    const auto filled = [&params](const char* key) { return params.contains(key) && params[key].is_array() && !params[key].empty(); };
    if (filled("assets") || filled("generators") || filled("site_parts")) {
        return "The building uses catalog assets, generators or a site.";
    }
    if (!params.contains("floors") || !params["floors"].is_array()) return "The job has no floors.";
    for (const Json& floor : params["floors"]) {
        for (const char* key : {"items", "generator_items", "strip_lights"}) {
            if (floor.contains(key) && floor[key].is_array() && !floor[key].empty()) {
                return "A floor holds furniture, generator items or light strips.";
            }
        }
        if (floor.contains("openings") && floor["openings"].is_array()) {
            for (const Json& opening : floor["openings"]) {
                if (opening.contains("asset") && !opening["asset"].is_null()) return "An opening uses a catalog asset.";
            }
        }
    }
    return {};
}

}

// The hash of the worker's Python files.
std::string workerCodeHash(const fs::path& scriptsFolder)
{
    if (scriptsFolder.empty()) return {};
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(scriptsFolder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = pathToUtf8(it->path().filename());
        if (it->is_directory(ec)) {
            if (name == "tests" || name == "experiments" || name == "__pycache__") it.disable_recursion_pending();
            continue;
        }
        if (it->path().extension() == ".py") files.push_back(it->path());
    }
    if (ec || files.empty()) return {};
    std::sort(files.begin(), files.end());
    std::uint64_t hash = 14695981039346656037ULL;
    const auto add = [&hash](std::string_view data) {
        for (const char c : data) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
    };
    for (const fs::path& file : files) {
        add(pathToUtf8(fs::path(fs::relative(file, scriptsFolder, ec).generic_wstring())));
        add("|");
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            add("unreadable");
            continue;
        }
        char buffer[1 << 16];
        while (in.read(buffer, sizeof(buffer)) || in.gcount() > 0) add(std::string_view(buffer, static_cast<std::size_t>(in.gcount())));
        add("\n");
    }
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
    return text;
}

// The prints of a job.
BuildPrints buildPrintsOf(const Json& job, std::string_view blenderVersion, std::string_view workerCode)
{
    BuildPrints prints;
    prints.blenderVersion = std::string(blenderVersion);
    const Json empty = Json::object();
    const Json& params = job.contains("params") && job["params"].is_object() ? job["params"] : empty;
    Json shared = params;
    shared.erase("floors");
    shared.erase("plan");
    shared.erase("partial");
    shared.erase("cache");
    std::string text = std::to_string(kBuildPrintsVersion) + "\n" + std::string(blenderVersion) + "\n" + std::string(workerCode) + "\n";
    text += shared.dump(-1, ' ', false, Json::error_handler_t::replace);
    text += '\n';
    if (params.contains("materials")) addStamps(text, params["materials"], "");
    if (params.contains("assets")) addStamps(text, params["assets"], "blend_file");
    prints.shared = hex(text);
    if (params.contains("floors") && params["floors"].is_array()) {
        for (const Json& floor : params["floors"]) {
            const std::string id = floor.contains("id") && floor["id"].is_string() ? floor["id"].get<std::string>() : std::string();
            prints.floors.emplace_back(id, hex(floor.dump(-1, ' ', false, Json::error_handler_t::replace)));
        }
    }
    return prints;
}

// Decides between a partial build and a build of everything.
PartialDecision decidePartialBuild(const Json& job, const BuildPrints& now, const std::optional<BuildPrints>& before,
                                   bool earlierFilesFound, bool forceFull)
{
    PartialDecision decision;
    const auto everything = [&decision](std::string reason) {
        decision.partial = false;
        decision.floors.clear();
        decision.reason = std::move(reason);
        return decision;
    };
    if (forceFull) return everything("Everything was asked for.");
    if (!before) return everything("There is no earlier build to start from.");
    if (before->jobId.empty()) return everything("The earlier build has no id.");
    if (!earlierFilesFound) return everything("The files of the earlier build are not all there.");
    if (before->shared != now.shared) return everything("Something the floors share changed.");
    if (before->floors.size() != now.floors.size()) return everything("A floor was added or removed.");
    for (std::size_t i = 0; i < now.floors.size(); ++i) {
        if (before->floors[i].first != now.floors[i].first || now.floors[i].first.empty()) {
            return everything("The floors changed their order or ids.");
        }
    }
    std::set<std::string> ids;
    for (const auto& floor : now.floors) ids.insert(floor.first);
    if (ids.size() != now.floors.size()) return everything("Two floors have the same id.");

    std::vector<std::string> changed;
    for (std::size_t i = 0; i < now.floors.size(); ++i) {
        if (before->floors[i].second != now.floors[i].second) changed.push_back(now.floors[i].first);
    }
    if (changed.empty()) return everything("No floor changed, so nothing says what to rebuild.");
    if (changed.size() == now.floors.size()) return everything("Every floor changed.");
    const Json empty = Json::object();
    const Json& params = job.contains("params") && job["params"].is_object() ? job["params"] : empty;
    if (const std::string reason = unsuitableReason(params); !reason.empty()) return everything(reason);
    decision.partial = true;
    decision.floors = std::move(changed);
    return decision;
}

// Puts the partial part in the job.
void addPartialToJob(Json& job, const PartialDecision& decision, std::string_view previousJob)
{
    Json partial = Json::object();
    partial["floors"] = decision.floors;
    partial["previous_job"] = std::string(previousJob);
    job["params"]["partial"] = std::move(partial);
}

// Writes the prints file.
bool writeBuildPrints(const fs::path& buildFolder, const BuildPrints& prints)
{
    Json json = Json::object();
    json["format"] = std::string(kBuildPrintsFormat);
    json["version"] = kBuildPrintsVersion;
    json["job_id"] = prints.jobId;
    json["blender_version"] = prints.blenderVersion;
    json["shared"] = prints.shared;
    Json floors = Json::array();
    for (const auto& floor : prints.floors) floors.push_back(Json{{"id", floor.first}, {"print", floor.second}});
    json["floors"] = std::move(floors);
    return fileio::writeAtomic(buildFolder / pathFromUtf8(kBuildPrintsFileName), json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n").ok();
}

// Reads the prints file.
std::optional<BuildPrints> readBuildPrints(const fs::path& buildFolder)
{
    const fs::path file = buildFolder / pathFromUtf8(kBuildPrintsFileName);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const Json json = Json::parse(buffer.str(), nullptr, false);
    if (!json.is_object() || json.value("format", std::string()) != kBuildPrintsFormat ||
        json.value("version", 0) != kBuildPrintsVersion) {
        return std::nullopt;
    }
    if (!json.contains("floors") || !json["floors"].is_array() || !json.contains("shared") || !json["shared"].is_string() ||
        !json.contains("job_id") || !json["job_id"].is_string() || !json.contains("blender_version") ||
        !json["blender_version"].is_string()) {
        return std::nullopt;
    }
    BuildPrints prints;
    prints.jobId = json["job_id"].get<std::string>();
    prints.blenderVersion = json["blender_version"].get<std::string>();
    prints.shared = json["shared"].get<std::string>();
    for (const Json& floor : json["floors"]) {
        if (!floor.is_object() || !floor.contains("id") || !floor["id"].is_string() || !floor.contains("print") ||
            !floor["print"].is_string()) {
            return std::nullopt;
        }
        prints.floors.emplace_back(floor["id"].get<std::string>(), floor["print"].get<std::string>());
    }
    return prints;
}

// Removes the prints file.
void removeBuildPrints(const fs::path& buildFolder)
{
    std::error_code ec;
    fs::remove(buildFolder / pathFromUtf8(kBuildPrintsFileName), ec);
}

// Says whether the files a partial build starts from are there.
bool partialStartFilesExist(const fs::path& buildFolder, bool writesFbx)
{
    std::error_code ec;
    std::vector<std::string_view> names{"building.blend", kPartialStateFileName};
    if (writesFbx) {
        names.push_back("building.fbx");
        names.push_back("materials.json");
    }
    return std::all_of(names.begin(), names.end(), [&](std::string_view name) {
        return fs::is_regular_file(buildFolder / pathFromUtf8(name), ec);
    });
}

namespace {

// The stamp of one file, or nothing when it is not a readable file.
std::optional<FileStamp> stampOf(const fs::path& file, std::string name)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return std::nullopt;
    const auto size = fs::file_size(file, ec);
    if (ec) return std::nullopt;
    const auto time = fs::last_write_time(file, ec);
    if (ec) return std::nullopt;
    return FileStamp{std::move(name), static_cast<long long>(size), static_cast<long long>(time.time_since_epoch().count())};
}

Json stampsToJson(const std::vector<FileStamp>& stamps)
{
    Json list = Json::array();
    for (const FileStamp& s : stamps) list.push_back(Json{{"name", s.name}, {"size", s.size}, {"time", s.time}});
    return list;
}

bool stampsFromJson(const Json& json, std::vector<FileStamp>& out)
{
    if (!json.is_array()) return false;
    for (const Json& entry : json) {
        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() || !entry.contains("size") ||
            !entry["size"].is_number_integer() || !entry.contains("time") || !entry["time"].is_number_integer()) {
            return false;
        }
        out.push_back({entry["name"].get<std::string>(), entry["size"].get<long long>(), entry["time"].get<long long>()});
    }
    return true;
}

std::optional<Json> readJsonFile(const fs::path& file)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    Json json = Json::parse(buffer.str(), nullptr, false);
    if (!json.is_object()) return std::nullopt;
    return json;
}

// Adds the stamps of the files a job's text values name.
void collectInputs(const Json& value, std::set<std::string>& paths)
{
    if (value.is_string()) {
        const std::string text = value.get<std::string>();
        if (text.size() < 4 || (text.find('/') == std::string::npos && text.find('\\') == std::string::npos)) return;
        std::error_code ec;
        const fs::path path = pathFromUtf8(text);
        if (!path.is_absolute() || !fs::is_regular_file(path, ec)) return;
        paths.insert(text);
        std::string extension = pathToUtf8(path.extension());
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (extension != ".blend") return;
        std::error_code parentWalk;
        for (fs::recursive_directory_iterator it(path.parent_path(), parentWalk), end; !parentWalk && it != end;
             it.increment(parentWalk)) {
            const fs::directory_entry& entry = *it;
            if (entry.is_regular_file(ec)) paths.insert(pathToUtf8(entry.path()));
        }
    } else if (value.is_array() || value.is_object()) {
        for (const Json& child : value) collectInputs(child, paths);
    }
}

}

// The stamps of the named files and folders.
std::vector<FileStamp> stampFiles(const fs::path& root, const std::vector<std::string>& files, const std::vector<std::string>& folders)
{
    std::vector<FileStamp> out;
    std::error_code ec;
    for (const std::string& name : files) {
        if (auto stamp = stampOf(root / pathFromUtf8(name), name)) out.push_back(std::move(*stamp));
    }
    for (const std::string& folder : folders) {
        const fs::path base = root / pathFromUtf8(folder);
        if (!fs::is_directory(base, ec)) continue;
        std::error_code baseWalk;
        for (fs::recursive_directory_iterator it(base, baseWalk), end; !baseWalk && it != end; it.increment(baseWalk)) {
            const fs::directory_entry& entry = *it;
            if (!entry.is_regular_file(ec)) continue;
            std::string name = pathToUtf8(fs::relative(entry.path(), root, ec));
            std::replace(name.begin(), name.end(), '\\', '/');
            if (auto stamp = stampOf(entry.path(), name)) out.push_back(std::move(*stamp));
        }
    }
    std::sort(out.begin(), out.end(), [](const FileStamp& a, const FileStamp& b) { return a.name < b.name; });
    return out;
}

// Checks every stamp against the file.
bool stampsHold(const fs::path& root, const std::vector<FileStamp>& stamps)
{
    if (stamps.empty()) return false;
    for (const FileStamp& stamp : stamps) {
        const auto now = stampOf(root / pathFromUtf8(stamp.name), stamp.name);
        if (!now || !(*now == stamp)) return false;
    }
    return true;
}

// Hashes the content of a file in words, 16 hex digits.
std::string fileContentPrint(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::uint64_t hash = 14695981039346656037ULL;
    std::vector<char> block(1 << 20);
    std::uint64_t length = 0;
    while (in) {
        in.read(block.data(), static_cast<std::streamsize>(block.size()));
        const std::size_t got = static_cast<std::size_t>(in.gcount());
        if (got == 0) break;
        length += got;
        std::size_t i = 0;
        for (; i + 8 <= got; i += 8) {
            std::uint64_t word;
            std::memcpy(&word, block.data() + i, 8);
            hash = (hash ^ word) * 1099511628211ULL;
            hash ^= hash >> 29;
        }
        for (; i < got; ++i) hash = (hash ^ static_cast<unsigned char>(block[i])) * 1099511628211ULL;
    }
    if (in.bad()) return {};
    hash ^= length * 0x9E3779B97F4A7C15ULL;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(hash));
    return out;
}

// The stamps of the library files a job names.
std::string jobInputsPrint(const Json& params)
{
    std::set<std::string> paths;
    Json copy = params;
    copy.erase("plan");
    copy.erase("output_folder");
    collectInputs(copy, paths);
    std::string text;
    for (const std::string& path : paths) text += path + "=" + stamp(path) + "\n";
    return hex(text);
}

// Writes the record of the files a build kept.
bool writeBuildFiles(const fs::path& buildFolder, const BuildFilesRecord& record)
{
    Json json = Json::object();
    json["format"] = std::string(kBuildFilesFormat);
    json["version"] = kKeptVersion;
    json["job_id"] = record.jobId;
    json["inputs"] = record.inputs;
    json["files"] = stampsToJson(record.files);
    return fileio::writeAtomic(buildFolder / pathFromUtf8(kBuildFilesFileName), json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n").ok();
}

// Reads the record of the files a build kept.
std::optional<BuildFilesRecord> readBuildFiles(const fs::path& buildFolder)
{
    const auto json = readJsonFile(buildFolder / pathFromUtf8(kBuildFilesFileName));
    if (!json || json->value("format", std::string()) != kBuildFilesFormat || json->value("version", 0) != kKeptVersion) return std::nullopt;
    if (!json->contains("job_id") || !(*json)["job_id"].is_string() || !json->contains("inputs") || !(*json)["inputs"].is_string() ||
        !json->contains("files")) {
        return std::nullopt;
    }
    BuildFilesRecord record;
    record.jobId = (*json)["job_id"].get<std::string>();
    record.inputs = (*json)["inputs"].get<std::string>();
    if (!stampsFromJson((*json)["files"], record.files)) return std::nullopt;
    return record;
}

// Removes the record.
void removeBuildFiles(const fs::path& buildFolder)
{
    std::error_code ec;
    fs::remove(buildFolder / pathFromUtf8(kBuildFilesFileName), ec);
}

// Says whether the last build can stand for this one.
bool canKeepBuild(const BuildPrints& now, const std::optional<BuildPrints>& before, std::string_view inputsNow,
                  const std::optional<BuildFilesRecord>& record, const fs::path& buildFolder)
{
    if (!before || !record || before->jobId.empty() || record->jobId != before->jobId) return false;
    if (!(*before == BuildPrints{now.shared, now.floors, before->jobId, now.blenderVersion})) return false;
    if (record->inputs != inputsNow) return false;
    const bool hasBlend = std::any_of(record->files.begin(), record->files.end(), [](const FileStamp& f) { return f.name == "building.blend"; });
    return hasBlend && stampsHold(buildFolder, record->files);
}

// The print of an export job.
std::string exportJobPrint(const Json& job, const Json& extra)
{
    Json copy = job;
    copy.erase("job_id");
    copy.erase("result_file");
    return hex(copy.dump(-1, ' ', false, Json::error_handler_t::replace) + "\n" + extra.dump(-1, ' ', false, Json::error_handler_t::replace));
}

// Writes the export prints.
bool writeExportPrints(const fs::path& folder, const ExportPrints& prints)
{
    Json json = Json::object();
    json["format"] = std::string(kExportPrintsFormat);
    json["version"] = kKeptVersion;
    json["job"] = prints.job;
    json["blend"] = Json{{"size", prints.blendSize}, {"time", prints.blendTime}, {"hash", prints.blendHash}};
    json["files"] = stampsToJson(prints.files);
    std::error_code ec;
    fs::create_directories(folder, ec);
    return fileio::writeAtomic(folder / pathFromUtf8(kExportPrintsFileName), json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n").ok();
}

// Reads the export prints.
std::optional<ExportPrints> readExportPrints(const fs::path& folder)
{
    const auto json = readJsonFile(folder / pathFromUtf8(kExportPrintsFileName));
    if (!json || json->value("format", std::string()) != kExportPrintsFormat || json->value("version", 0) != kKeptVersion) return std::nullopt;
    if (!json->contains("job") || !(*json)["job"].is_string() || !json->contains("blend") || !(*json)["blend"].is_object() ||
        !json->contains("files")) {
        return std::nullopt;
    }
    const Json& blend = (*json)["blend"];
    if (!blend.contains("size") || !blend["size"].is_number_integer() || !blend.contains("time") || !blend["time"].is_number_integer() ||
        !blend.contains("hash") || !blend["hash"].is_string()) {
        return std::nullopt;
    }
    ExportPrints prints;
    prints.job = (*json)["job"].get<std::string>();
    prints.blendSize = blend["size"].get<long long>();
    prints.blendTime = blend["time"].get<long long>();
    prints.blendHash = blend["hash"].get<std::string>();
    if (!stampsFromJson((*json)["files"], prints.files)) return std::nullopt;
    return prints;
}

// Removes the export prints.
void removeExportPrints(const fs::path& folder)
{
    std::error_code ec;
    fs::remove(folder / pathFromUtf8(kExportPrintsFileName), ec);
}

// Takes the present stamp of one file into the export prints.
bool refreshExportPrintFile(const fs::path& folder, const std::string& name)
{
    std::optional<ExportPrints> prints = readExportPrints(folder);
    if (!prints) return false;
    const auto now = stampOf(folder / pathFromUtf8(name), name);
    if (!now) return false;
    for (FileStamp& stamp : prints->files) {
        if (stamp.name != name) continue;
        stamp = *now;
        return writeExportPrints(folder, *prints);
    }
    return false;
}

// The prints of what an export just left.
ExportPrints exportPrintsNow(std::string job, const fs::path& blendFile, const fs::path& folder)
{
    ExportPrints prints;
    prints.job = std::move(job);
    if (const auto stamp = stampOf(blendFile, "building.blend")) {
        prints.blendSize = stamp->size;
        prints.blendTime = stamp->time;
    }
    prints.blendHash = fileContentPrint(blendFile);
    std::error_code ec;
    std::vector<std::string> names;
    std::error_code folderWalk;
    for (fs::recursive_directory_iterator it(folder, folderWalk), end; !folderWalk && it != end;
         it.increment(folderWalk)) {
        const fs::directory_entry& entry = *it;
        if (!entry.is_regular_file(ec)) continue;
        std::string name = pathToUtf8(fs::relative(entry.path(), folder, ec));
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name == kExportPrintsFileName || name == "export_report.json" || name.rfind(".staging", 0) == 0) continue;
        // A send writes the library manifest after the export, so a manifest left by the last send is not part of it.
        if (name.size() >= kLibraryManifestSuffix.size() &&
            name.compare(name.size() - kLibraryManifestSuffix.size(), kLibraryManifestSuffix.size(), kLibraryManifestSuffix) == 0) {
            continue;
        }
        names.push_back(std::move(name));
    }
    prints.files = stampFiles(folder, names, {});
    return prints;
}

// Says whether the last export can stand for this one.
bool canKeepExport(std::string_view jobPrint, const fs::path& blendFile, const std::optional<ExportPrints>& before, const fs::path& folder)
{
    if (!before || before->job != jobPrint || before->blendHash.empty()) return false;
    const auto stamp = stampOf(blendFile, "building.blend");
    if (!stamp) return false;
    const bool sameStamp = stamp->size == before->blendSize && stamp->time == before->blendTime;
    if (!sameStamp && (stamp->size != before->blendSize || fileContentPrint(blendFile) != before->blendHash)) return false;
    return stampsHold(folder, before->files);
}

}
