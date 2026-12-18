#include "plynth/core/Build.h"
#include "plynth/core/Shells.h"
#include "plynth/core/LicenseReport.h"

#include "BlenderPaths.h"
#include "BuildLockFiles.h"
#include "FileIo.h"
#include "catalog/MapExtras.h"

#include "plynth/core/Addons.h"
#include "plynth/core/BuildPartial.h"
#include "plynth/core/BuildPreview.h"
#include "plynth/core/BuildResolve.h"
#include "plynth/core/BlenderJob.h"
#include "plynth/core/GeneratorBuild.h"
#include "plynth/core/Generators.h"
#include "plynth/core/JobProgress.h"
#include "plynth/core/PathLength.h"
#include "plynth/core/Openings.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/BuildChoices.h"
#include "plynth/core/catalog/MaterialInfo.h"
#include "plynth/core/native/GlbWriter.h"
#include "plynth/core/native/NativeBuild.h"

#include <nlohmann/json.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

using lockfile::createExclusive;
using lockfile::epochSeconds;
using lockfile::lockIsLive;

// Holds build.lock while a build runs and removes it at the end.
class BuildLock {
public:
    // Takes the lock. False when a live lock is there.
    bool take(const fs::path& file)
    {
        std::ostringstream text;
        const ProcessIdentity me = currentProcess();
        text << me.pid << " " << me.startKey << " " << epochSeconds() << "\n";
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (createExclusive(file, text.str())) {
                file_ = file;
                return true;
            }
            std::error_code ec;
            if (!fs::exists(file, ec)) continue;
            if (lockIsLive(file)) return false;
            fs::remove(file, ec);
        }
        return false;
    }

    ~BuildLock()
    {
        if (file_.empty()) return;
        std::error_code ec;
        fs::remove(file_, ec);
    }

private:
    fs::path file_;
};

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

// The middle point of the wall.
Vec2 middleOfWall(const Floor& floor, const Wall& wall)
{
    const WallCurve curve = wallCurve(floor, wall);
    if (!curve.valid) return {};
    return pointAlong(curve, curve.length / 2.0);
}

// A path in the file form, or null when empty.
Json pathOrNull(const fs::path& path)
{
    return path.empty() ? Json(nullptr) : Json(pathToUtf8(path));
}

// The error code with this stable name. None when unknown.
ErrorCode errorCodeFromName(std::string_view name)
{
    for (const ErrorCode code : allErrorCodes()) {
        if (errorCodeName(code) == name) return code;
    }
    return ErrorCode::None;
}

// Writes the report of a build to build/build.json.
Status writeReport(const fs::path& folder, const BuildReport& report)
{
    const std::string text = buildReportToJson(report).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    return fileio::writeAtomic(folder / pathFromUtf8(kBuildReportFileName), text);
}

// The sentence the progress file shows for a stage that has no worker step of its own.
std::string_view buildStageMessage(BuildStage stage)
{
    switch (stage) {
    case BuildStage::Preparing: return "Checking the plan";
    case BuildStage::Blender: return "Starting Blender";
    case BuildStage::Finishing: return "Writing the report";
    case BuildStage::Done: return "Done";
    }
    return "Checking the plan";
}

// Milliseconds since a start.
long long since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// A warning about add-ons that belongs to the whole build, not to one object.
BuildProblem addonWarning(std::string message)
{
    BuildProblem problem;
    problem.code = std::string(kGeneratorUnavailableProblem);
    problem.severity = BuildSeverity::Warning;
    problem.message = std::move(message);
    problem.step = std::string(kCheckStep);
    return problem;
}

// Removes a file or a folder with everything in it. A link or junction is removed itself, never what it
// points at.
void removeTree(const fs::path& path)
{
    const DWORD attributes = blenderpaths::attributesOf(path);
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    const std::wstring name = blenderpaths::longPath(path);
    const bool link = (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    if (!link && (attributes & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(name.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        DeleteFileW(name.c_str());
        return;
    }
    if (!link) {
        std::vector<std::wstring> inside;
        WIN32_FIND_DATAW found{};
        const HANDLE find = FindFirstFileExW(blenderpaths::longPath(path / L"*").c_str(), FindExInfoBasic, &found,
                                             FindExSearchNameMatch, nullptr, 0);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring entry = found.cFileName;
                if (entry != L"." && entry != L"..") inside.push_back(entry);
            } while (FindNextFileW(find, &found));
            FindClose(find);
        }
        for (const std::wstring& entry : inside) removeTree(path / entry);
    }
    RemoveDirectoryW(name.c_str());
}

// Removes the add-on folder of one job when the run ends, however it ends. It only ever removes a folder that
// was not there before this run.
class JobFolderGuard {
public:
    // Remembers the folder when nothing is there yet. Says whether it may be used.
    bool claim(const fs::path& folder)
    {
        if (blenderpaths::attributesOf(folder) != INVALID_FILE_ATTRIBUTES) return false;
        folder_ = folder;
        return true;
    }

    // Removes the folder now.
    void release()
    {
        if (folder_.empty()) return;
        removeTree(folder_);
        folder_.clear();
    }

    ~JobFolderGuard() { release(); }

private:
    fs::path folder_;
};

// Says whether a name is that of a job's add-on folder: plynth-ext- and eight hex digits.
bool isJobFolderName(std::wstring_view name)
{
    constexpr std::wstring_view prefix = L"plynth-ext-";
    if (name.size() != prefix.size() + 8 || !name.starts_with(prefix)) return false;
    return std::all_of(name.begin() + prefix.size(), name.end(),
                       [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'); });
}

// Removes the add-on folders of earlier jobs that a killed Plynth or a held file left in the temp folder, once
// they are older than twice the longest build. A temp folder that shares a folder with Blender's user folders
// is not looked at.
void removeOldJobFolders(const BlenderInstall& blender)
{
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    if (ec || temp.empty() || !temp.is_absolute() || blenderpaths::namesBlenderFoundation(temp)) return;
    const BlenderUserFolders folders = blenderUserFolders(blender);
    std::vector<fs::path> kept{folders.config, folders.scripts, folders.extensions, folders.datafiles, folders.blenderKitData};
    if (const std::wstring app = blenderpaths::environmentText(L"APPDATA"); !app.empty()) {
        kept.push_back(fs::path(app) / L"Blender Foundation");
    }
    for (const fs::path& other : kept) {
        if (!other.empty() && blenderpaths::overlaps(temp, other)) return;
    }

    FILETIME nowTime{};
    GetSystemTimeAsFileTime(&nowTime);
    const auto ticks = [](const FILETIME& time) {
        return (static_cast<unsigned long long>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    const unsigned long long now = ticks(nowTime);
    const unsigned long long oldest = static_cast<unsigned long long>(kBuildTimeout.count()) * 2ULL * 10000000ULL;

    std::vector<std::wstring> named;
    WIN32_FIND_DATAW found{};
    const HANDLE find = FindFirstFileExW(blenderpaths::longPath(temp / L"plynth-ext-*").c_str(), FindExInfoBasic, &found,
                                         FindExSearchNameMatch, nullptr, 0);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = found.cFileName;
        if (isJobFolderName(name)) named.push_back(name);
    } while (FindNextFileW(find, &found));
    FindClose(find);
    // The times are read from the folder itself, because the listing may hold older copies of them.
    for (const std::wstring& name : named) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(blenderpaths::longPath(temp / name).c_str(), GetFileExInfoStandard, &data)) continue;
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const unsigned long long written = ticks(data.ftLastWriteTime);
        if (written < now && now - written > oldest) removeTree(temp / name);
    }
}

}

// projectFolder / "build".
fs::path buildFolder(const fs::path& projectFolder)
{
    return projectFolder / pathFromUtf8(kBuildFolderName);
}

// Sixteen hex digits that change when the plan or the project settings change. The export mode is left out, so
// switching it never makes a build out of date.
std::string planFingerprint(const Project& project)
{
    ProjectSettings settings = project.settings;
    settings.exportMode = ExportMode::Single;
    std::string text = planToJson(project.plan).dump();
    text += '\n';
    text += settingsToJson(settings).dump();
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(fnv1a(text)));
    return out;
}

// The maps of every material inside an asset, as absolute paths. Empty when info.json cannot be read or has no
// material maps yet.
namespace {

std::vector<BuildAssetMaterial> assetMaterialsOf(const fs::path& folder)
{
    std::vector<BuildAssetMaterial> out;
    const AssetInfoRead read = readAssetInfo(folder / pathFromUtf8(kAssetInfoFileName), pathToUtf8(folder.filename()));
    if (!read.status.ok()) return out;
    const auto file = [&folder](const MaterialMap& map) {
        return map.file.empty() ? fs::path() : folder / pathFromUtf8(map.file);
    };
    for (const AssetMaterial& m : read.info.materialMaps) {
        BuildAssetMaterial material;
        material.name = m.name;
        material.baseColor = file(m.maps.baseColor);
        material.normal = file(m.maps.normal);
        material.roughness = file(m.maps.roughness);
        material.metallic = file(m.maps.metallic);
        material.opacity = file(m.maps.opacity);
        material.occlusion = file(m.maps.occlusion);
        for (const MapChannel channel : extraMapChannels()) {
            const MaterialMap& map = materialMap(m.maps, channel);
            if (map.origin != MapOrigin::None && !map.file.empty()) material.extraMaps[channel] = file(map);
        }
        if (!material.extraMaps.empty()) material.surface = m.maps.surface;
        material.uvMap = m.uvMap;
        material.source = m.source;
        out.push_back(std::move(material));
    }
    return out;
}

}

// A BuildAssetSource that asks the catalog.
BuildAssetSource buildAssetSourceFor(const AssetCatalog& catalog)
{
    return [&catalog](std::string_view assetId) -> std::optional<BuildAssetState> {
        const std::optional<AssetRecord> record = catalog.asset(assetId);
        if (!record) return std::nullopt;
        BuildAssetState state;
        state.blendFile = record->folder / pathFromUtf8(kAssetBlendFileName);
        std::error_code ec;
        if (record->state == AssetState::Broken) {
            state.broken = true;
            state.problem = record->problem;
        } else if (!fs::is_regular_file(state.blendFile, ec)) {
            state.broken = true;
            state.problem = "asset.blend is missing.";
        }
        if (!state.broken) {
            state.materials = assetMaterialsOf(record->folder);
            const AssetInfoRead read =
                readAssetInfo(record->folder / pathFromUtf8(kAssetInfoFileName), pathToUtf8(record->folder.filename()));
            if (read.status.ok()) {
                state.materialNames = read.info.materials;
                state.parts = read.info.parts;
                state.lights = read.info.lights;
                state.glows = assetGlowLooks(read.info.lights, read.info.glows, read.info.pieces);
            }
        }
        if (record->size.width > 0.0 && record->size.height > 0.0) {
            state.size = ItemSize{record->size.width, record->size.depth, record->size.height};
        }
        return state;
    };
}

// A BuildMaterialSource that asks the catalog.
BuildMaterialSource buildMaterialSourceFor(const MaterialCatalog& catalog)
{
    auto cache = std::make_shared<std::map<std::string, std::optional<BuildMaterialState>>>();
    return [&catalog, cache](std::string_view materialId) -> std::optional<BuildMaterialState> {
        const std::string key(materialId);
        if (const auto found = cache->find(key); found != cache->end()) return found->second;
        std::optional<BuildMaterialState> result;
        if (const std::optional<MaterialRecord> record = catalog.material(materialId)) {
            BuildMaterialState state;
            state.material.id = key;
            state.material.tileSize = record->tileSize;
            if (record->state == MaterialState::Broken) {
                state.broken = true;
                state.problem = record->problem;
            } else {
                const MaterialInfoRead read = catalog.info(materialId);
                if (!read.status.ok()) {
                    state.broken = true;
                    state.problem = read.status.message;
                } else {
                    const auto absolute = [&](const MaterialMap& map) {
                        return map.file.empty() ? fs::path() : record->folder / pathFromUtf8(map.file);
                    };
                    state.material.tileSize = read.info.tileSize;
                    if (read.info.uvOffset && ((*read.info.uvOffset)[0] != 0.0 || (*read.info.uvOffset)[1] != 0.0)) {
                        state.material.uvOffset = read.info.uvOffset;
                    }
                    if (read.info.uvRotation && *read.info.uvRotation != 0.0) state.material.uvRotation = read.info.uvRotation;
                    state.material.baseColor = absolute(read.info.maps.baseColor);
                    state.material.normal = absolute(read.info.maps.normal);
                    state.material.roughness = absolute(read.info.maps.roughness);
                    state.material.metallic = absolute(read.info.maps.metallic);
                    state.material.opacity = absolute(read.info.maps.opacity);
                    state.material.occlusion = absolute(read.info.maps.occlusion);
                    for (const MapChannel channel : extraMapChannels()) {
                        const MaterialMap& map = materialMap(read.info.maps, channel);
                        if (map.origin != MapOrigin::None && !map.file.empty()) state.material.extraMaps[channel] = absolute(map);
                    }
                    if (!state.material.extraMaps.empty()) state.material.surface = read.info.maps.surface;
                    std::error_code ec;
                    std::vector<MapChannel> listed(allMapChannels().begin(), allMapChannels().end());
                    listed.insert(listed.end(), extraMapChannels().begin(), extraMapChannels().end());
                    for (const MapChannel channel : listed) {
                        const MaterialMap& map = materialMap(read.info.maps, channel);
                        if (!map.file.empty() && !fs::is_regular_file(record->folder / pathFromUtf8(map.file), ec)) {
                            state.broken = true;
                            state.problem = map.file + " is missing.";
                            break;
                        }
                    }
                }
            }
            result = std::move(state);
        }
        cache->emplace(key, result);
        return result;
    };
}

namespace {

// The middle of a ring's area, or its first point when that middle lies outside it. Empty for no points.
std::optional<Vec2> middleOfRing(const std::vector<Vec2>& ring)
{
    if (ring.empty()) return std::nullopt;
    double twice = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    const Vec2 o = ring.front();
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a{ring[i].x - o.x, ring[i].y - o.y};
        const Vec2 b{ring[(i + 1) % ring.size()].x - o.x, ring[(i + 1) % ring.size()].y - o.y};
        const double cross = a.x * b.y - b.x * a.y;
        twice += cross;
        cx += (a.x + b.x) * cross;
        cy += (a.y + b.y) * cross;
    }
    if (std::fabs(twice) < 1e-12) return o;
    const Vec2 middle{o.x + cx / (3.0 * twice), o.y + cy / (3.0 * twice)};
    if (!insidePolygon(middle, ring)) return o;
    return middle;
}

// Where an overhang of this upper floor is: the middle of its widest piece. Empty when it has none.
std::optional<Vec2> overhangPosition(const Plan& plan, std::string_view upperFloorId)
{
    const std::optional<std::size_t> index = floorIndex(plan, upperFloorId);
    if (!index || *index == 0) return std::nullopt;
    const std::vector<PlanArea> over = overhangArea(plan, *index - 1);
    const PlanArea* widest = nullptr;
    for (const PlanArea& area : over) {
        if (!widest || planAreaSize(area) > planAreaSize(*widest)) widest = &area;
    }
    if (!widest) return std::nullopt;
    return middleOfRing(widest->outline);
}

}

// Where on the plan a problem's object is.
std::optional<Vec2> problemPosition(const Plan& plan, const BuildProblem& problem)
{
    if (problem.object.empty()) return std::nullopt;
    if (const RoofSection* entry = findRoofSection(plan, problem.object)) return Vec2{entry->x, entry->y};
    if (const StairCore* core = findStairCore(plan, problem.object)) {
        std::vector<Vec2> ring;
        for (const PlanXY& p : core->outline) ring.push_back({p.x, p.y});
        return middleOfRing(ring);
    }
    if (problem.code == "floor_overhang" && findFloor(plan, problem.object)) return overhangPosition(plan, problem.object);
    const Floor* floor = findFloorContaining(plan, problem.object);
    if (!floor) return std::nullopt;

    if (const Canopy* c = findCanopy(*floor, problem.object)) {
        std::vector<Vec2> ring;
        for (const PlanXY& p : c->outline) ring.push_back({p.x, p.y});
        return middleOfRing(ring);
    }

    for (const Shell& shell : floor->shells) {
        const bool mine = shell.id == problem.object ||
                          std::any_of(shell.openings.begin(), shell.openings.end(), [&](const ShellOpening& o) { return o.id == problem.object; });
        if (!mine) continue;
        std::vector<Vec2> ring;
        for (const PlanXY& p : shell.outline) ring.push_back({p.x, p.y});
        return shellCentre(ring);
    }

    if (const SlatScreen* s = findSlatScreen(*floor, problem.object)) {
        if (const Wall* w = findWall(*floor, s->wall)) return middleOfWall(*floor, *w);
        return std::nullopt;
    }

    if (const Column* column = findColumn(*floor, problem.object)) return Vec2{column->x, column->y};

    if (const Point* p = findPoint(*floor, problem.object)) return positionOf(*p);
    if (const Wall* w = findWall(*floor, problem.object)) return middleOfWall(*floor, *w);
    if (const Opening* o = findOpening(*floor, problem.object)) {
        const OpeningPlacement placement = openingPlacement(*floor, *o);
        if (!placement.valid) return std::nullopt;
        return placement.centre;
    }
    if (const Item* i = findItem(*floor, problem.object)) return Vec2{i->x, i->y};
    if (const Stair* st = findStair(*floor, problem.object)) return Vec2{st->x, st->y};
    if (const Room* r = findRoom(*floor, problem.object)) {
        const RoomShape shape = roomShape(*floor, *r);
        if (shape.closed) return shape.labelPoint;
        Vec2 sum;
        int n = 0;
        for (const Id& wallId : r->walls) {
            const Wall* w = findWall(*floor, wallId);
            if (!w) continue;
            const Vec2 m = middleOfWall(*floor, *w);
            sum.x += m.x;
            sum.y += m.y;
            ++n;
        }
        if (n == 0) return std::nullopt;
        return Vec2{sum.x / n, sum.y / n};
    }
    return std::nullopt;
}

// "preparing", "blender", "finishing" or "done".
std::string_view buildStageName(BuildStage stage)
{
    switch (stage) {
    case BuildStage::Preparing: return "preparing";
    case BuildStage::Blender: return "blender";
    case BuildStage::Finishing: return "finishing";
    case BuildStage::Done: return "done";
    }
    return "preparing";
}

// How many problems are errors.
int BuildReport::errorCount() const
{
    return static_cast<int>(std::count_if(problems.begin(), problems.end(),
                                          [](const BuildProblem& p) { return p.severity == BuildSeverity::Error; }));
}

// How many problems are warnings.
int BuildReport::warningCount() const
{
    return static_cast<int>(problems.size()) - errorCount();
}

namespace {

// True when the job has furniture or catalog assets, the work a step cache saves.
bool jobHasItemsOrAssets(const Json& params)
{
    if (params.contains("assets") && params["assets"].is_array() && !params["assets"].empty()) return true;
    if (!params.contains("floors") || !params["floors"].is_array()) return false;
    for (const Json& floor : params["floors"]) {
        for (const char* key : {"items", "generator_items"}) {
            if (floor.contains(key) && floor[key].is_array() && !floor[key].empty()) return true;
        }
    }
    return false;
}

}

// Builds a project.
BuildReport runBuild(const BuildRequest& request, const std::function<void(const BuildProgress&)>& onProgress,
                     std::stop_token stop)
{
    const auto started = std::chrono::steady_clock::now();
    BuildReport report;
    JobProgressFile* progressFile = nullptr;
    const auto progress = [&](BuildStage stage, const BlenderProgress& blender = {}) {
        if (progressFile) progressFile->update(buildStageName(stage), blender, buildStageMessage(stage));
        if (!onProgress) return;
        BuildProgress p;
        p.stage = stage;
        p.blender = blender;
        onProgress(p);
    };
    progress(BuildStage::Preparing);

    std::error_code ec;
    if (!fs::is_directory(request.projectFolder, ec)) {
        report.status = fail(ErrorCode::NotFound, "The project folder " + pathToUtf8(request.projectFolder) + " does not exist.");
        return report;
    }
    if (report.status = checkBuildable(request.project.plan); !report.status.ok()) return report;
    if (request.engine == BuildEngine::Native) return runNativeBuild(request, onProgress, stop);
    if (!request.blender.usable()) {
        report.status = fail(ErrorCode::BlenderNotFound, "There is no usable Blender to build with.");
        return report;
    }
    if (report.status = checkBuildPaths(request.projectFolder); !report.status.ok()) return report;

    const fs::path folder = buildFolder(request.projectFolder);
    fs::create_directories(folder, ec);
    if (ec) {
        report.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder) + " could not be created.");
        return report;
    }
    BuildLock lock;
    if (!lock.take(folder / pathFromUtf8(kBuildLockFileName))) {
        report.status = fail(ErrorCode::InUse, "Another build of this project is running.");
        return report;
    }
    // Made only once this job holds the lock: a second attempt that is turned away never touches the cancel marker of
    // the job that runs. It ends before the lock is released, so no marker outlives the job.
    const lockfile::CancelWatch cancelWatch(folder, stop);
    stop = cancelWatch.token();

    report.jobId = newJobId("build");
    report.startedAt = sessionNow();
    // Made after the lock, so the file is removed before the lock and a reader never sees it without one.
    JobProgressFile shownProgress(folder, "build", report.jobId, report.startedAt);
    shownProgress.update(buildStageName(BuildStage::Preparing), {}, buildStageMessage(BuildStage::Preparing));
    progressFile = &shownProgress;
    report.planFingerprint = planFingerprint(request.project);
    report.blenderVersion = request.blender.version ? formatBlenderVersion(*request.blender.version) : std::string();

    removeOldJobFolders(request.blender);

    std::unique_ptr<AssetCatalog> catalog;
    std::unique_ptr<MaterialCatalog> materialCatalog;
    BuildAssetSource source;
    BuildMaterialSource materialSource;
    std::optional<GeneratorLibrary> generators;
    if (request.library) {
        Status opened;
        catalog = AssetCatalog::open(*request.library, opened);
        if (catalog) source = buildAssetSourceFor(*catalog);
        materialCatalog = MaterialCatalog::open(*request.library, opened);
        if (materialCatalog) materialSource = buildMaterialSourceFor(*materialCatalog);
        generators = loadGeneratorFolder(request.library->generators);
    }
    const GeneratorLibrary none{};
    const GeneratorLibrary* library = source ? (generators ? &*generators : &none) : nullptr;

    std::optional<AddonCache> addons;
    if (const AddonCacheRead saved = readAddonCache(addonCacheFile()); saved.status.ok() && saved.cache &&
                                                                       addonCacheMatches(*saved.cache, request.blender)) {
        addons = saved.cache;
    }

    // Only a build that would copy asks Blender, and then the fresh answer alone decides what is built and copied.
    std::vector<BuildProblem> addonProblems;
    bool probed = false;
    const bool wouldCopy = !request.addonSource.empty() && makeGeneratorBuildPlan(request.project.plan, library, addons).needsAddons;
    if (wouldCopy) {
        const fs::path extensions = blenderUserFolders(request.blender).extensions;
        if (!request.addonSource.is_absolute() || extensions.empty() || !blenderpaths::sameText(request.addonSource, extensions)) {
            addonProblems.push_back(addonWarning(
                "Add-ons are copied only from the extensions folder of the Blender that builds, so none was copied for the generators."));
        } else {
            const BlenderRunOptions probeRun{true, std::min<std::chrono::seconds>(kAddonProbeTimeout, request.run.timeout),
                                             request.run.scriptsFolder};
            const AddonProbe probe = probeAddons(request.blender, addonCacheFile(), probeRun, stop);
            if (probe.status.code == ErrorCode::Cancelled) {
                report.status = probe.status;
                report.elapsedMs = since(started);
                return report;
            }
            if (probe.status.ok()) {
                addons = probe.cache;
                probed = true;
            } else {
                addons.reset();
                addonProblems.push_back(addonWarning("No add-on was copied for the generators. " + probe.status.message));
            }
        }
    }

    const auto checkStart = std::chrono::steady_clock::now();
    // The build works from the resolved copy: varied furniture and materials, picked doors and windows, props.
    const BuildChoices choices = buildChoicesFrom(catalog.get(), materialCatalog.get());
    const ResolvedBuild resolved = resolveBuild(request.project, choices);
    const BuildPlan plan = makeBuildPlan(resolved.project, source, materialSource, library, addons, &choices);
    report.steps.push_back({std::string(kCheckStep), since(checkStart)});

    BlenderRunOptions runOptions = request.run;
    runOptions.factoryStartup = true;
    runOptions.extensionsFolder.clear();
    JobFolderGuard jobFolder;
    if (probed && plan.generators.needsAddons) {
        std::vector<std::string> wanted;
        for (const BuildGenerator& generator : plan.generators.generators) {
            wanted.insert(wanted.end(), generator.addons.begin(), generator.addons.end());
        }
        std::error_code tempError;
        const fs::path temp = fs::temp_directory_path(tempError);
        const fs::path own = tempError ? fs::path() : temp / pathFromUtf8(newJobId("plynth-ext"));
        AddonFolderCopy copy;
        if (own.empty() || !jobFolder.claim(own)) {
            copy.status = fail(ErrorCode::CannotWrite, "No new folder for the copies could be made in the temp folder.");
        } else {
            copy = prepareAddonFolder(own, request.addonSource, request.blender, *addons, wanted, stop);
        }
        if (copy.status.code == ErrorCode::Cancelled && stop.stop_requested()) {
            jobFolder.release();
            report.status = copy.status;
            report.elapsedMs = since(started);
            return report;
        }
        if (copy.status.ok()) {
            runOptions.extensionsFolder = own;
        } else {
            jobFolder.release();
            addonProblems.push_back(addonWarning("The add-ons the generators need were not copied. " + copy.status.message));
        }
    }
    report.problems = plan.problems;
    report.problems.insert(report.problems.end(), addonProblems.begin(), addonProblems.end());

    const fs::path resultFile = folder / pathFromUtf8(kResultFileName);
    Json job = makeBuildJob(resolved.project, plan, request.settings, request.projectFolder, report.jobId, resultFile);
    if (request.reuse && jobHasItemsOrAssets(job["params"])) {
        job["params"]["cache"] = Json{{"folder", pathToUtf8(folder / pathFromUtf8("cache"))}, {"version", 1}};
        // Issue 174: step results shared by every project of the library, beside the library export cache.
        if (request.library && !request.library->root.empty()) {
            job["params"]["cache"]["library_folder"] = pathToUtf8(request.library->root / pathFromUtf8(kLibraryBuildCacheFolder));
        }
    }

    // Rebuilding only the changed floors. The prints of the last build go before Blender starts, so a build that
    // dies halfway is never taken for a good one; the new prints are written when this build is done.
    const std::string workerCode = workerCodeHash(request.run.scriptsFolder.empty() ? blenderScriptsFolder() : request.run.scriptsFolder);
    BuildPrints prints = buildPrintsOf(job, report.blenderVersion, workerCode);
    prints.jobId = report.jobId;
    const std::optional<BuildPrints> before = readBuildPrints(folder);
    PartialDecision decision = decidePartialBuild(job, prints, before, partialStartFilesExist(folder, request.settings.writeFbx), request.full);

    // Issue 170: the same inputs and the same files as the last build keep it, with no Blender run.
    // The record is written after a build with reuse off as well, so the next build can keep what this one made.
    const std::string inputs = jobInputsPrint(job["params"]);
    BuildReport lastReport;
    bool keep = false;
    if (request.reuse && !request.full && canKeepBuild(prints, before, inputs, readBuildFiles(folder), folder)) {
        const BuildReportRead last = readBuildReport(request.projectFolder);
        std::error_code keepError;
        if (last.status.ok() && !last.report.blendFile.empty() && fs::is_regular_file(last.report.blendFile, keepError)) {
            lastReport = last.report;
            keep = true;
        }
    }
    if (!keep) {
        removeBuildPrints(folder);
        removeBuildFiles(folder);
    }

    // The files that say what this build used, written for a kept build as well.
    const auto writeUsed = [&]() -> Status {
        Json built = Json::object();
        built["plan_fingerprint"] = report.planFingerprint;
        built["plan"] = planToJson(resolved.project.plan);
        const std::string planText = built.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (Status written = fileio::writeAtomic(folder / pathFromUtf8(kBuiltPlanFileName), planText); !written.ok()) return written;
        UsedItems used;
        used.planFingerprint = report.planFingerprint;
        for (const BuildAsset& asset : plan.assets) used.assets.push_back(asset.id);
        for (const BuildMaterial& material : plan.materials) used.materials.push_back(material.id);
        return writeUsedItems(folder / pathFromUtf8(kUsedItemsFileName), used);
    };
    if (keep) {
        const std::string newId = report.jobId;
        const SessionTime newStart = report.startedAt;
        const std::vector<BuildStepTime> checkSteps = report.steps;
        report = lastReport;
        report.jobId = newId;
        report.startedAt = newStart;
        report.planFingerprint = planFingerprint(request.project);
        report.steps = checkSteps;
        report.kept = true;
        report.reusedResults = 0;
        report.rebuiltFloors.clear();
        report.fullBuildReason.clear();
        report.elapsedMs = since(started);
        if (report.status = writeUsed(); !report.status.ok()) return report;
        if (report.status = writeReport(folder, report); !report.status.ok()) return report;
        progress(BuildStage::Done);
        return report;
    }

    progress(BuildStage::Blender);
    const auto runWorker = [&](const Json& worldJob) {
        return runBlenderJob(
            request.blender.executable, worldJob, folder, runOptions,
            [&](const BlenderProgress& p) { progress(BuildStage::Blender, p); }, stop);
    };
    BlenderJobRun run;
    if (decision.partial) {
        Json partialJob = job;
        addPartialToJob(partialJob, decision, before->jobId);
        const auto partialStart = std::chrono::steady_clock::now();
        run = runWorker(partialJob);
        bool usable = run.status.ok();
        std::string why = run.status.message;
        if (usable) {
            const BuildWorkerOutput probe = readBuildResult(run.result, report.jobId);
            usable = probe.header.status.ok();
            why = probe.header.status.message;
        }
        // Anything that went wrong gives a build of everything at once, unless the user stopped it or it ran so
        // long that a second run would only repeat the wait.
        const bool stopped = run.status.code == ErrorCode::Cancelled;
        const bool tooLong = run.status.code == ErrorCode::BlenderFailed && run.errorCode.empty() &&
                             since(partialStart) > std::chrono::duration_cast<std::chrono::milliseconds>(request.run.timeout).count() / 2;
        if (!usable && !stopped && !tooLong) {
            decision.partial = false;
            decision.floors.clear();
            decision.reason = "The partial build did not finish: " + why;
            run = runWorker(job);
        }
    } else {
        run = runWorker(job);
    }
    report.fullBuildReason = decision.partial ? std::string() : decision.reason;
    if (decision.partial) report.rebuiltFloors = decision.floors;
    report.logFile = folder / pathFromUtf8(kBlenderLogFileName);

    progress(BuildStage::Finishing);
    if (!run.status.ok()) {
        report.status = run.status;
        report.errorCode = run.errorCode;
        if (run.status.code == ErrorCode::BlenderFailed) {
            report.status.message += "\nThe log is in " + pathToUtf8(report.logFile);
        }
        report.elapsedMs = since(started);
        if (run.status.code == ErrorCode::Cancelled && stop.stop_requested()) return report;
        writeReport(folder, report);
        return report;
    }

    const BuildWorkerOutput out = readBuildResult(run.result, report.jobId);
    if (!out.header.status.ok()) {
        report.status = fail(ErrorCode::BlenderFailed, out.header.status.message + "\nThe log is in " + pathToUtf8(report.logFile));
        report.errorCode = out.header.errorCode;
        report.elapsedMs = since(started);
        writeReport(folder, report);
        return report;
    }
    report.blenderVersion = out.header.blenderVersion;
    report.blendFile = folder / pathFromUtf8(out.blendFile);
    if (!out.fbxFile.empty()) report.fbxFile = folder / pathFromUtf8(out.fbxFile);
    if (!out.materialsFile.empty()) report.materialsFile = folder / pathFromUtf8(out.materialsFile);
    report.objects = out.objects;
    report.triangles = out.triangles;
    report.counts = out.counts;
    report.steps.insert(report.steps.end(), out.steps.begin(), out.steps.end());
    report.problems.insert(report.problems.end(), out.problems.begin(), out.problems.end());
    report.elapsedMs = since(started);

    if (const Json& outJson = run.result; outJson.is_object() && outJson.contains("output") && outJson["output"].is_object()) {
        const Json& reused = outJson["output"].contains("reused_results") ? outJson["output"]["reused_results"] : Json();
        if (reused.is_number_integer() && reused.get<long long>() > 0) report.reusedResults = static_cast<int>(reused.get<long long>());
    }
    if (Status written = writeUsed(); !written.ok()) {
        report.status = written;
        return report;
    }
    // The next build compares itself with these. A build that cannot write them only loses the shortcut.
    writeBuildPrints(folder, prints);
    {
        std::vector<std::string> names{std::string(kBuildBlendFileName), std::string(kPartialStateFileName)};
        if (!out.fbxFile.empty()) names.push_back(out.fbxFile);
        if (!out.materialsFile.empty()) names.push_back(out.materialsFile);
        writeBuildFiles(folder, {report.jobId, inputs,
                                 stampFiles(folder, names, {std::string(kBuildTexturesFolder), std::string(kBuildPreviewFolder),
                                                            std::string(kBuildPreviewTexturesFolder)})});
    }
    if (Status written = writeReport(folder, report); !written.ok()) {
        report.status = written;
        return report;
    }
    progress(BuildStage::Done);
    return report;
}

// The native form of runBuild: the same checks, lock and report, with the meshes made in memory and written as GLB.
BuildReport runNativeBuild(const BuildRequest& request, const std::function<void(const BuildProgress&)>& onProgress,
                           std::stop_token stop)
{
    const auto started = std::chrono::steady_clock::now();
    BuildReport report;
    report.engine = BuildEngine::Native;
    JobProgressFile* progressFile = nullptr;
    const auto progress = [&](BuildStage stage, const BlenderProgress& step = {}) {
        if (progressFile) {
            progressFile->update(buildStageName(stage), step,
                                 stage == BuildStage::Blender && !step.step.empty() ? "Building: " + step.step : std::string(buildStageMessage(stage)));
        }
        if (!onProgress) return;
        BuildProgress p;
        p.stage = stage;
        p.blender = step;
        onProgress(p);
    };
    progress(BuildStage::Preparing);

    std::error_code ec;
    if (!fs::is_directory(request.projectFolder, ec)) {
        report.status = fail(ErrorCode::NotFound, "The project folder " + pathToUtf8(request.projectFolder) + " does not exist.");
        return report;
    }
    if (report.status = checkBuildable(request.project.plan); !report.status.ok()) return report;
    if (report.status = checkBuildPaths(request.projectFolder); !report.status.ok()) return report;

    const fs::path folder = buildFolder(request.projectFolder);
    fs::create_directories(folder, ec);
    if (ec) {
        report.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder) + " could not be created.");
        return report;
    }
    BuildLock lock;
    if (!lock.take(folder / pathFromUtf8(kBuildLockFileName))) {
        report.status = fail(ErrorCode::InUse, "Another build of this project is running.");
        return report;
    }
    const lockfile::CancelWatch cancelWatch(folder, stop);
    stop = cancelWatch.token();

    report.jobId = newJobId("build");
    report.startedAt = sessionNow();
    JobProgressFile shownProgress(folder, "build", report.jobId, report.startedAt);
    shownProgress.update(buildStageName(BuildStage::Preparing), {}, buildStageMessage(BuildStage::Preparing));
    progressFile = &shownProgress;
    report.planFingerprint = planFingerprint(request.project);

    std::unique_ptr<AssetCatalog> catalog;
    std::unique_ptr<MaterialCatalog> materialCatalog;
    BuildAssetSource source;
    BuildMaterialSource materialSource;
    std::optional<GeneratorLibrary> generators;
    if (request.library) {
        Status opened;
        catalog = AssetCatalog::open(*request.library, opened);
        if (catalog) source = buildAssetSourceFor(*catalog);
        materialCatalog = MaterialCatalog::open(*request.library, opened);
        if (materialCatalog) materialSource = buildMaterialSourceFor(*materialCatalog);
        generators = loadGeneratorFolder(request.library->generators);
    }
    const GeneratorLibrary none{};
    const GeneratorLibrary* library = source ? (generators ? &*generators : &none) : nullptr;

    // A Blender build that was kept or partial must not be mistaken for this one.
    removeBuildPrints(folder);

    const auto checkStart = std::chrono::steady_clock::now();
    const BuildChoices choices = buildChoicesFrom(catalog.get(), materialCatalog.get());
    const ResolvedBuild resolved = resolveBuild(request.project, choices);
    const BuildPlan plan = makeBuildPlan(resolved.project, source, materialSource, library, std::nullopt, &choices);
    report.steps.push_back({std::string(kCheckStep), since(checkStart)});
    report.problems = plan.problems;
    for (const GeneratorFloorBuild& floor : plan.generators.floors) {
        if (floor.items.empty()) continue;
        BuildProblem problem;
        problem.code = std::string(kGeneratorUnavailableProblem);
        problem.severity = BuildSeverity::Warning;
        problem.message = "Generator items are built by Blender, so the native engine left them out.";
        problem.floor = floor.floor;
        problem.step = std::string(kCheckStep);
        report.problems.push_back(std::move(problem));
    }

    NativeBuildInput input;
    input.project = &resolved.project;
    input.plan = &plan;
    input.settings = request.settings;
    input.library = request.library;
    if (request.blender.usable()) input.blender = request.blender;
    input.onStep = [&](std::string_view step, int index, int count) {
        BlenderProgress p;
        p.step = std::string(step);
        p.index = index;
        p.count = count;
        p.message = "Building: " + p.step;
        progress(BuildStage::Blender, p);
    };
    progress(BuildStage::Blender);
    NativeBuildOutcome outcome = buildNativeScene(input, stop);
    report.steps.insert(report.steps.end(), outcome.steps.begin(), outcome.steps.end());
    report.problems.insert(report.problems.end(), outcome.problems.begin(), outcome.problems.end());
    report.objects = outcome.objects;
    report.triangles = outcome.triangles;
    report.counts = outcome.counts;
    progress(BuildStage::Finishing);
    if (!outcome.status.ok()) {
        report.status = outcome.status;
        report.elapsedMs = since(started);
        if (outcome.status.code == ErrorCode::Cancelled && stop.stop_requested()) return report;
        writeReport(folder, report);
        return report;
    }

    const auto writeStart = std::chrono::steady_clock::now();
    GlbWriteOptions options;
    options.embedTextures = false;
    options.extras = true;
    const fs::path glb = folder / pathFromUtf8(kBuildGlbFileName);
    if (Status written = writeGlb(outcome.scene, glb, options); !written.ok()) {
        report.status = written;
        report.elapsedMs = since(started);
        writeReport(folder, report);
        return report;
    }
    report.steps.push_back({"write_glb", since(writeStart)});
    report.glbFile = glb;
    report.elapsedMs = since(started);

    Json built = Json::object();
    built["plan_fingerprint"] = report.planFingerprint;
    built["plan"] = planToJson(resolved.project.plan);
    const std::string planText = built.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    if (Status written = fileio::writeAtomic(folder / pathFromUtf8(kBuiltPlanFileName), planText); !written.ok()) {
        report.status = written;
        return report;
    }
    UsedItems used;
    used.planFingerprint = report.planFingerprint;
    for (const BuildAsset& asset : plan.assets) used.assets.push_back(asset.id);
    for (const BuildMaterial& material : plan.materials) used.materials.push_back(material.id);
    if (Status written = writeUsedItems(folder / pathFromUtf8(kUsedItemsFileName), used); !written.ok()) {
        report.status = written;
        return report;
    }
    if (Status written = writeReport(folder, report); !written.ok()) {
        report.status = written;
        return report;
    }
    progress(BuildStage::Done);
    return report;
}

// Writes the cancel marker when a build or an export holds a live lock.
bool requestCancel(const fs::path& projectFolder)
{
    const fs::path folder = buildFolder(projectFolder);
    const fs::path lock = folder / pathFromUtf8(kBuildLockFileName);
    std::error_code ec;
    if (!fs::exists(lock, ec) || !lockIsLive(lock)) return false;
    return fileio::writeAtomic(folder / pathFromUtf8(kBuildCancelFileName), "cancel\n").ok();
}

// The report in the file form.
Json buildReportToJson(const BuildReport& report)
{
    Json json = Json::object();
    json["format"] = std::string(kBuildReportFormat);
    json["version"] = kBuildReportVersion;
    json["ok"] = report.status.ok();
    if (report.status.ok()) {
        json["error"] = nullptr;
    } else {
        Json error = Json::object();
        error["code"] = std::string(errorCodeName(report.status.code));
        error["message"] = report.status.message;
        error["worker_code"] = report.errorCode.empty() ? Json(nullptr) : Json(report.errorCode);
        json["error"] = std::move(error);
    }
    json["job_id"] = report.jobId;
    json["started_at"] = formatSessionTime(report.startedAt);
    json["elapsed_ms"] = report.elapsedMs;
    json["blender_version"] = report.blenderVersion;
    json["plan_fingerprint"] = report.planFingerprint;
    Json outputs = Json::object();
    outputs["blend_file"] = pathOrNull(report.blendFile);
    outputs["fbx_file"] = pathOrNull(report.fbxFile);
    outputs["materials_file"] = pathOrNull(report.materialsFile);
    outputs["log_file"] = pathOrNull(report.logFile);
    if (report.engine == BuildEngine::Native) outputs["glb_file"] = pathOrNull(report.glbFile);
    json["outputs"] = std::move(outputs);
    if (report.engine == BuildEngine::Native) json["engine"] = std::string(buildEngineName(report.engine));
    json["objects"] = report.objects;
    json["triangles"] = report.triangles;
    Json counts = Json::object();
    counts["wall_solids"] = report.counts.wallSolids;
    counts["openings_cut"] = report.counts.openingsCut;
    counts["fills"] = report.counts.fills;
    counts["rooms"] = report.counts.rooms;
    counts["items"] = report.counts.items;
    counts["materials"] = report.counts.materials;
    counts["slabs"] = report.counts.slabs;
    counts["stairs"] = report.counts.stairs;
    counts["roofs"] = report.counts.roofs;
    counts["collision"] = report.counts.collision;
    counts["generators"] = report.counts.generators;
    json["counts"] = std::move(counts);
    Json steps = Json::array();
    for (const BuildStepTime& s : report.steps) steps.push_back(Json{{"step", s.step}, {"ms", s.ms}});
    json["steps"] = std::move(steps);
    Json problems = Json::array();
    for (const BuildProblem& p : report.problems) problems.push_back(buildProblemToJson(p));
    json["problems"] = std::move(problems);
    if (!report.rebuiltFloors.empty()) json["rebuilt_floors"] = report.rebuiltFloors;
    if (report.kept) json["kept"] = true;
    if (report.reusedResults > 0) json["reused_results"] = report.reusedResults;
    json["error_count"] = report.errorCount();
    json["warning_count"] = report.warningCount();
    return json;
}

// Reads build/build.json.
BuildReportRead readBuildReport(const fs::path& projectFolder)
{
    BuildReportRead result;
    const fs::path file = buildFolder(projectFolder) / pathFromUtf8(kBuildReportFileName);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "There is no build report in " + pathToUtf8(buildFolder(projectFolder)) + ".");
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The build report " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    const Json json = Json::parse(in, nullptr, false);
    const auto bad = [&](const std::string& why, const std::string& where) {
        result.status = fail(ErrorCode::BadFile, "The build report is not valid: " + why, where);
        result.report = {};
        return result;
    };
    if (json.is_discarded() || !json.is_object()) return bad("It is not a JSON object.", "");

    try {
        const auto text = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            if (!object.contains(key) || !object[key].is_string()) throw std::string(where + "/" + key);
            return object[key].get<std::string>();
        };
        const auto whole = [&](const Json& object, const char* key, const std::string& where) -> long long {
            if (!object.contains(key) || !object[key].is_number_integer() || object[key].get<long long>() < 0) {
                throw std::string(where + "/" + key);
            }
            return object[key].get<long long>();
        };
        const auto path = [&](const Json& object, const char* key, const std::string& where) -> fs::path {
            if (!object.contains(key)) throw std::string(where + "/" + key);
            if (object[key].is_null()) return {};
            if (!object[key].is_string()) throw std::string(where + "/" + key);
            return pathFromUtf8(object[key].get<std::string>());
        };
        const auto optionalText = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            if (!object.contains(key)) throw std::string(where + "/" + key);
            if (object[key].is_null()) return {};
            if (!object[key].is_string()) throw std::string(where + "/" + key);
            return object[key].get<std::string>();
        };

        if (text(json, "format", "") != kBuildReportFormat) throw std::string("/format");
        if (!json.contains("version") || json["version"] != kBuildReportVersion) throw std::string("/version");
        BuildReport& report = result.report;
        if (!json.contains("ok") || !json["ok"].is_boolean()) throw std::string("/ok");
        if (!json["ok"].get<bool>()) {
            if (!json.contains("error")) throw std::string("/error");
            const Json& error = json["error"];
            if (!error.is_object()) throw std::string("/error");
            report.status.code = errorCodeFromName(text(error, "code", "/error"));
            if (report.status.code == ErrorCode::None) throw std::string("/error/code");
            report.status.message = text(error, "message", "/error");
            report.errorCode = optionalText(error, "worker_code", "/error");
        }
        report.jobId = text(json, "job_id", "");
        const auto time = parseSessionTime(text(json, "started_at", ""));
        if (!time) throw std::string("/started_at");
        report.startedAt = *time;
        report.elapsedMs = whole(json, "elapsed_ms", "");
        report.blenderVersion = text(json, "blender_version", "");
        report.planFingerprint = text(json, "plan_fingerprint", "");
        if (!json.contains("outputs") || !json["outputs"].is_object()) throw std::string("/outputs");
        report.blendFile = path(json["outputs"], "blend_file", "/outputs");
        report.fbxFile = path(json["outputs"], "fbx_file", "/outputs");
        if (json["outputs"].contains("materials_file")) report.materialsFile = path(json["outputs"], "materials_file", "/outputs");
        report.logFile = path(json["outputs"], "log_file", "/outputs");
        if (json["outputs"].contains("glb_file")) report.glbFile = path(json["outputs"], "glb_file", "/outputs");
        if (json.contains("engine")) {
            const std::optional<BuildEngine> engine = json["engine"].is_string() ? buildEngineFromName(json["engine"].get<std::string>()) : std::nullopt;
            if (!engine) throw std::string("/engine");
            report.engine = *engine;
        }
        report.objects = whole(json, "objects", "");
        report.triangles = whole(json, "triangles", "");
        if (!json.contains("counts") || !json["counts"].is_object()) throw std::string("/counts");
        const Json& counts = json["counts"];
        report.counts.wallSolids = static_cast<int>(whole(counts, "wall_solids", "/counts"));
        report.counts.openingsCut = static_cast<int>(whole(counts, "openings_cut", "/counts"));
        report.counts.fills = static_cast<int>(whole(counts, "fills", "/counts"));
        report.counts.rooms = static_cast<int>(whole(counts, "rooms", "/counts"));
        report.counts.items = static_cast<int>(whole(counts, "items", "/counts"));
        if (counts.contains("materials")) report.counts.materials = static_cast<int>(whole(counts, "materials", "/counts"));
        if (counts.contains("slabs")) report.counts.slabs = static_cast<int>(whole(counts, "slabs", "/counts"));
        if (counts.contains("stairs")) report.counts.stairs = static_cast<int>(whole(counts, "stairs", "/counts"));
        if (counts.contains("roofs")) report.counts.roofs = static_cast<int>(whole(counts, "roofs", "/counts"));
        if (counts.contains("collision")) report.counts.collision = static_cast<int>(whole(counts, "collision", "/counts"));
        if (counts.contains("generators")) report.counts.generators = static_cast<int>(whole(counts, "generators", "/counts"));
        if (json.contains("rebuilt_floors")) {
            if (!json["rebuilt_floors"].is_array()) throw std::string("/rebuilt_floors");
            for (const Json& floor : json["rebuilt_floors"]) {
                if (!floor.is_string()) throw std::string("/rebuilt_floors");
                report.rebuiltFloors.push_back(floor.get<std::string>());
            }
        }
        if (json.contains("kept")) {
            if (!json["kept"].is_boolean()) throw std::string("/kept");
            report.kept = json["kept"].get<bool>();
        }
        if (json.contains("reused_results")) report.reusedResults = static_cast<int>(whole(json, "reused_results", ""));
        if (!json.contains("steps") || !json["steps"].is_array()) throw std::string("/steps");
        for (std::size_t i = 0; i < json["steps"].size(); ++i) {
            const std::string where = "/steps/" + std::to_string(i);
            report.steps.push_back({text(json["steps"][i], "step", where), whole(json["steps"][i], "ms", where)});
        }
        if (!json.contains("problems") || !json["problems"].is_array()) throw std::string("/problems");
        for (std::size_t i = 0; i < json["problems"].size(); ++i) {
            const std::string where = "/problems/" + std::to_string(i);
            const Json& p = json["problems"][i];
            BuildProblem problem;
            problem.code = text(p, "code", where);
            const auto severity = buildSeverityFromName(text(p, "severity", where));
            if (!severity) throw std::string(where + "/severity");
            problem.severity = *severity;
            problem.message = text(p, "message", where);
            problem.floor = optionalText(p, "floor", where);
            problem.object = optionalText(p, "object", where);
            problem.step = text(p, "step", where);
            report.problems.push_back(std::move(problem));
        }
    } catch (const std::string& where) {
        return bad("The field " + where + " is missing or has the wrong type.", where);
    }
    return result;
}

// Reads build/materials.json.
BuiltMaterialsRead readBuiltMaterials(const fs::path& projectFolder)
{
    BuiltMaterialsRead result;
    const fs::path file = buildFolder(projectFolder) / pathFromUtf8(kBuildMaterialsFileName);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "There is no " + std::string(kBuildMaterialsFileName) + " in " + pathToUtf8(buildFolder(projectFolder)) + ".");
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    const Json json = Json::parse(in, nullptr, false);
    const auto bad = [&](const std::string& where) {
        result.status = fail(ErrorCode::BadFile, "The built materials file is not valid: the field " + where + " is missing or has the wrong type.", where);
        result.materials.clear();
        result.objects.clear();
        return result;
    };
    if (json.is_discarded() || !json.is_object()) return bad("");

    try {
        const auto text = [](const Json& object, const char* key, const std::string& where) -> std::string {
            if (!object.is_object() || !object.contains(key) || !object[key].is_string() || object[key].get<std::string>().empty()) {
                throw std::string(where + "/" + key);
            }
            return object[key].get<std::string>();
        };
        const auto optionalText = [](const Json& object, const char* key, const std::string& where) -> std::string {
            if (!object.contains(key)) throw std::string(where + "/" + key);
            if (object[key].is_null()) return {};
            if (!object[key].is_string()) throw std::string(where + "/" + key);
            return object[key].get<std::string>();
        };
        const auto array = [](const Json& object, const char* key) -> const Json& {
            if (!object.contains(key) || !object[key].is_array()) throw std::string(std::string("/") + key);
            return object[key];
        };

        if (text(json, "format", "") != kBuildMaterialsFormat) throw std::string("/format");
        if (!json.contains("version") || json["version"] != kBuildMaterialsVersion) throw std::string("/version");
        const Json& materials = array(json, "materials");
        for (std::size_t i = 0; i < materials.size(); ++i) {
            const std::string where = "/materials/" + std::to_string(i);
            const Json& m = materials[i];
            BuiltMaterial built;
            built.name = text(m, "name", where);
            built.material = optionalText(m, "material", where);
            built.surface = optionalText(m, "surface", where);
            if (!m.contains("maps") || !m["maps"].is_object()) throw std::string(where + "/maps");
            const Json& maps = m["maps"];
            const std::string mapsWhere = where + "/maps";
            built.baseColor = pathFromUtf8(text(maps, "base_color", mapsWhere));
            built.normal = pathFromUtf8(text(maps, "normal", mapsWhere));
            built.roughness = pathFromUtf8(text(maps, "roughness", mapsWhere));
            built.metallic = pathFromUtf8(text(maps, "metallic", mapsWhere));
            built.opacity = pathFromUtf8(optionalText(maps, "opacity", mapsWhere));
            built.occlusion = pathFromUtf8(optionalText(maps, "occlusion", mapsWhere));
            for (const MapChannel channel : extraMapChannels()) {
                const std::string key(mapChannelName(channel));
                if (maps.contains(key) && !maps[key].is_null()) built.extraMaps[channel] = pathFromUtf8(text(maps, key.c_str(), mapsWhere));
            }
            if (m.contains("surface_values")) {
                MaterialMaps holder;
                for (const auto& entry : built.extraMaps) materialMap(holder, entry.first).origin = MapOrigin::File;
                if (const auto problem = mapextras::surfaceFromJson(m["surface_values"], where + "/surface_values", holder)) {
                    throw problem->where;
                }
                built.surfaceValues = holder.surface;
            }
            if (m.contains("asset")) built.asset = optionalText(m, "asset", where);
            if (m.contains("source_name")) built.sourceName = optionalText(m, "source_name", where);
            if (m.contains("glass")) {
                if (!m["glass"].is_boolean()) throw std::string(where + "/glass");
                built.glass = m["glass"].get<bool>();
            }
            if (const auto problem = mapextras::sourceSurfaceFromJson(m, where, built.source, "alpha_source")) throw problem->where;
            const std::string mode = text(m, "alpha_mode", where);
            if (mode == "opaque") built.alphaMode = AlphaMode::Opaque;
            else if (mode == "blend") built.alphaMode = AlphaMode::Blend;
            else throw std::string(where + "/alpha_mode");
            if (m.contains("tile_size")) {
                const Json& tile = m["tile_size"];
                const auto number = [&](const char* key) -> double {
                    if (!tile.is_object() || !tile.contains(key) || !tile[key].is_number() || !(tile[key].get<double>() > 0.0)) {
                        throw std::string(where + "/tile_size/" + key);
                    }
                    return tile[key].get<double>();
                };
                built.tileSize = TileSize{number("width"), number("height")};
            }
            if (m.contains("uv_offset")) {
                const Json& offset = m["uv_offset"];
                if (!offset.is_array() || offset.size() != 2 || !offset[0].is_number() || !offset[1].is_number()) {
                    throw std::string(where + "/uv_offset");
                }
                built.uvOffset = std::array<double, 2>{offset[0].get<double>(), offset[1].get<double>()};
            }
            if (m.contains("uv_rotation")) {
                if (!m["uv_rotation"].is_number()) throw std::string(where + "/uv_rotation");
                built.uvRotation = m["uv_rotation"].get<double>();
            }
            if (m.contains("emission")) {
                const Json& glow = m["emission"];
                const std::string glowWhere = where + "/emission";
                if (!glow.is_object() || !glow.contains("colour") || !glow["colour"].is_array() || glow["colour"].size() != 3) {
                    throw std::string(glowWhere + "/colour");
                }
                std::array<double, 3> colour{};
                for (std::size_t c = 0; c < 3; ++c) {
                    if (!glow["colour"][c].is_number()) throw std::string(glowWhere + "/colour");
                    colour[c] = glow["colour"][c].get<double>();
                }
                if (!glow.contains("strength") || !glow["strength"].is_number() || !(glow["strength"].get<double>() >= 0.0)) {
                    throw std::string(glowWhere + "/strength");
                }
                built.emissionColour = colour;
                built.emissionStrength = glow["strength"].get<double>();
            }
            result.materials.push_back(std::move(built));
        }
        const Json& objects = array(json, "objects");
        for (std::size_t i = 0; i < objects.size(); ++i) {
            const std::string where = "/objects/" + std::to_string(i);
            BuiltObjectSlots slots;
            slots.object = text(objects[i], "name", where);
            const Json& list = array(objects[i], "slots");
            for (const Json& slot : list) {
                if (!slot.is_string() || slot.get<std::string>().empty()) throw std::string(where + "/slots");
                slots.slotNames.push_back(slot.get<std::string>());
            }
            result.objects.push_back(std::move(slots));
        }
    } catch (const std::string& where) {
        return bad(where);
    }
    return result;
}

}
