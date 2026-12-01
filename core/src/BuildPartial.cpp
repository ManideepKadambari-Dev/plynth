#include "plynth/core/BuildPartial.h"

#include "FileIo.h"

#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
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
        for (const char* key : {"items", "generator_items", "dressing", "strip_lights"}) {
            if (floor.contains(key) && floor[key].is_array() && !floor[key].empty()) {
                return "A floor holds furniture, generator items, set dressing or light strips.";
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

// The prints of a job.
BuildPrints buildPrintsOf(const Json& job, std::string_view blenderVersion)
{
    BuildPrints prints;
    prints.blenderVersion = std::string(blenderVersion);
    const Json empty = Json::object();
    const Json& params = job.contains("params") && job["params"].is_object() ? job["params"] : empty;
    Json shared = params;
    shared.erase("floors");
    shared.erase("plan");
    shared.erase("partial");
    std::string text = std::to_string(kBuildPrintsVersion) + "\n" + std::string(blenderVersion) + "\n";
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

}
