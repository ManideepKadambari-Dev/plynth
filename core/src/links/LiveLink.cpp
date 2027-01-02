#include <plynth/core/LiveLink.h>

#include "LivePaint.h"

#include "../FileIo.h"
#include "../export/AssemblyTransforms.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/SplitLevels.h>

#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <fstream>
#include <mutex>
#include <numbers>
#include <set>
#include <system_error>

namespace plynth {

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;
using Matrix = std::array<double, 16>;

constexpr std::string_view kLivePlan = "plan.json";
constexpr std::string_view kLiveAssembly = "assembly.json";
constexpr std::string_view kLiveParts = "parts.json";
constexpr std::string_view kLiveBase = "base.json";
constexpr std::string_view kLivePaint = "paint.json";
constexpr std::string_view kLiveMessage = "change.json";
constexpr std::string_view kWaitsVaried = "Variation picks the furniture in this project, so a new piece may become another one with the next build and sync.";
constexpr std::string_view kWaitsShell = "The building in Unreal is a shell only, so this change shows after the next build and sync.";

// Reads a JSON file. Null when it is missing or broken.
Json readJson(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return nullptr;
    Json json = Json::parse(in, nullptr, false);
    return json.is_discarded() ? Json() : json;
}

// Multiplies two matrices.
Matrix times(const Matrix& a, const Matrix& b)
{
    Matrix out{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            for (int k = 0; k < 4; ++k) out[r * 4 + c] += a[r * 4 + k] * b[k * 4 + c];
        }
    }
    return out;
}

// The matrix of a place and its turns about X, then Y, then Z, in radians.
Matrix poseMatrix(const Vec3& at, double rx, double ry, double rz)
{
    const double cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry), cz = std::cos(rz), sz = std::sin(rz);
    return {cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx, at.x,
            sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx, at.y,
            -sy,     cy * sx,                cy * cx,                at.z,
            0.0,     0.0,                    0.0,                    1.0};
}

// The inverse of a matrix that only turns and moves.
Matrix undone(const Matrix& m)
{
    Matrix out{m[0], m[4], m[8], 0.0, m[1], m[5], m[9], 0.0, m[2], m[6], m[10], 0.0, 0.0, 0.0, 0.0, 1.0};
    for (int r = 0; r < 3; ++r) out[r * 4 + 3] = -(out[r * 4] * m[3] + out[r * 4 + 1] * m[7] + out[r * 4 + 2] * m[11]);
    return out;
}

// Where something stands in the building: its matrix and the part of its turn that is about the vertical.
struct Pose {
    Matrix matrix{};
    double turn = 0.0; // radians
    double tiltX = 0.0;
    double tiltY = 0.0;
};

// The pose the build gives an item.
Pose poseOf(const Item& item, const Floor& floor, double elevation)
{
    const ItemPlacement p = itemPlacement(item, elevation + levelAt(floor, {item.x, item.y}));
    return {poseMatrix(p.location, p.rotationX, p.rotationY, p.rotationZ), p.rotationZ, item.tiltX, item.tiltY};
}

// The pose of a light marker.
Pose poseOf(const LightMarker& light, const Floor& floor, double elevation)
{
    const double turn = -light.rotation * std::numbers::pi / 180.0;
    return {poseMatrix({light.x, -light.y, elevation + levelAt(floor, {light.x, light.y}) + light.z}, 0.0, 0.0, turn), turn, 0.0, 0.0};
}

// Moves a light's transform along with the thing it belongs to. The tilt must be the same before and after.
AssemblyTransform movedLight(AssemblyTransform t, const Matrix& move, double turned)
{
    const Vec3 at = t.location;
    t.location = {move[0] * at.x + move[1] * at.y + move[2] * at.z + move[3],
                  move[4] * at.x + move[5] * at.y + move[6] * at.z + move[7],
                  move[8] * at.x + move[9] * at.y + move[10] * at.z + move[11]};
    const double degrees = turned * 180.0 / std::numbers::pi;
    t.rotationZDegrees = std::remainder(t.rotationZDegrees + degrees, 360.0);
    if (t.rotation) t.rotation->z = std::remainder(t.rotation->z + degrees, 360.0);
    return t;
}

// An item without the values that only say where it stands.
Item withoutPlace(Item item)
{
    item.id.clear();
    item.x = item.y = item.z = item.rotation = item.tiltX = item.tiltY = 0.0;
    item.room.reset();
    item.wall.reset();
    item.on.reset();
    item.onCeiling = false;
    return item;
}

// A light marker without the values that only say where it stands.
LightMarker withoutPlace(LightMarker light)
{
    light.x = light.y = light.z = light.rotation = 0.0;
    light.room.reset();
    return light;
}

// Gathers the change for the things of one kind, items or light markers, on a floor.
class Changes {
public:
    Changes(const LiveBase& base, LiveChange& out) : base_(base), out_(out) {}

    // Takes what was sent for a thing out of the building.
    void remove(const Id& id)
    {
        if (!known(id)) {
            out_.needsBuild = true;
            return;
        }
        if (const auto parts = base_.parts.find(id); parts != base_.parts.end()) {
            for (const LiveBase::Part& part : parts->second) out_.parts.push_back({part.mesh, transformOfMatrix(part.matrix), std::nullopt});
        }
        if (const auto lights = base_.lights.find(id); lights != base_.lights.end()) {
            for (const LiveLight& light : lights->second) out_.lights.push_back({light.name, std::nullopt});
        }
    }

    // Moves what was sent for a thing from its old pose to the new one.
    void move(const Id& id, const Pose& from, const Pose& to)
    {
        if (!known(id)) {
            out_.needsBuild = true;
            return;
        }
        const Matrix by = times(to.matrix, undone(from.matrix));
        if (const auto parts = base_.parts.find(id); parts != base_.parts.end()) {
            for (const LiveBase::Part& part : parts->second) {
                out_.parts.push_back({part.mesh, transformOfMatrix(part.matrix), transformOfMatrix(times(by, part.matrix))});
            }
        }
        const auto lights = base_.lights.find(id);
        if (lights == base_.lights.end()) return;
        if (from.tiltX != to.tiltX || from.tiltY != to.tiltY) {
            out_.needsBuild = true;
            return;
        }
        for (const LiveLight& light : lights->second) out_.lights.push_back({light.name, movedLight(*light.to, by, to.turn - from.turn)});
    }

    // Puts one more copy of a thing that was sent at another pose. Its lights wait for a build.
    void copy(const Id& like, const Pose& from, const Pose& to)
    {
        const auto parts = base_.parts.find(like);
        if (parts == base_.parts.end()) {
            out_.needsBuild = true;
            return;
        }
        const Matrix by = times(to.matrix, undone(from.matrix));
        for (const LiveBase::Part& part : parts->second) {
            out_.copies.push_back({part.mesh, transformOfMatrix(part.matrix), transformOfMatrix(times(by, part.matrix))});
        }
        if (base_.lights.count(like)) out_.needsBuild = true;
    }

private:
    bool known(const Id& id) const { return base_.parts.count(id) || base_.lights.count(id); }

    const LiveBase& base_;
    LiveChange& out_;
};

// Compares the items of a floor, and puts the old ones back into the plan that is compared as a whole.
void itemChanges(const LiveBase& base, const Floor& was, double wasLevel, Floor& now, double nowLevel, Changes& changes, bool& needsBuild)
{
    std::map<Id, const Item*> old;
    for (const Item& item : was.items) old[item.id] = &item;
    std::set<Id> kept;
    for (const Item& item : now.items) {
        const auto before = old.find(item.id);
        if (before != old.end()) {
            kept.insert(item.id);
            if (*before->second == item) continue;
            if (isGeneratorItem(item) || !(withoutPlace(*before->second) == withoutPlace(item))) {
                needsBuild = true;
                continue;
            }
            const Pose from = poseOf(*before->second, was, wasLevel);
            const Pose to = poseOf(item, now, nowLevel);
            if (from.matrix != to.matrix) changes.move(item.id, from, to);
            continue;
        }
        const Item* like = nullptr;
        for (const Item& other : was.items) {
            if (!isGeneratorItem(item) && base.parts.count(other.id) && withoutPlace(other) == withoutPlace(item)) like = &other;
            if (like) break;
        }
        if (like) changes.copy(like->id, poseOf(*like, was, wasLevel), poseOf(item, now, nowLevel));
        else needsBuild = true;
    }
    for (const Item& item : was.items) {
        if (!kept.count(item.id)) changes.remove(item.id);
    }
    now.items = was.items;
}

// Compares the light markers of a floor, and puts the old ones back into the plan that is compared as a whole.
void lightChanges(const Floor& was, double wasLevel, Floor& now, double nowLevel, Changes& changes, bool& needsBuild)
{
    std::map<Id, const LightMarker*> old;
    for (const LightMarker& light : was.lights) old[light.id] = &light;
    std::set<Id> kept;
    for (const LightMarker& light : now.lights) {
        const auto before = old.find(light.id);
        if (before == old.end()) {
            needsBuild = true;
            continue;
        }
        kept.insert(light.id);
        if (*before->second == light) continue;
        if (!(withoutPlace(*before->second) == withoutPlace(light))) {
            needsBuild = true;
            continue;
        }
        const Pose from = poseOf(*before->second, was, wasLevel);
        const Pose to = poseOf(light, now, nowLevel);
        if (from.matrix != to.matrix) changes.move(light.id, from, to);
        // A fixture Plynth builds round the light is part of the building's own meshes.
        if (light.fixture) needsBuild = true;
    }
    for (const LightMarker& light : was.lights) {
        if (kept.count(light.id)) continue;
        changes.remove(light.id);
        if (light.fixture) needsBuild = true;
    }
    now.lights = was.lights;
}

// A transform as the message holds it, with the keys of the assembly file.
Json transformJson(const AssemblyTransform& t)
{
    const auto vec = [](const Vec3& v) { return Json::array({v.x, v.y, v.z}); };
    Json json = Json::object();
    json["location"] = vec(t.location);
    json["rotation_z_degrees"] = t.rotationZDegrees;
    if (t.rotation) json["rotation"] = vec(*t.rotation);
    json["scale"] = vec(t.scale);
    return json;
}

// The places of every part by the id of the item it belongs to, from a parts file.
std::map<Id, std::vector<LiveBase::Part>> partsOf(const Json& json)
{
    std::map<Id, std::vector<LiveBase::Part>> out;
    if (!json.is_object() || !json.contains("meshes")) return out;
    for (const Json& mesh : json["meshes"]) {
        if (!mesh.contains("placements") || mesh.value("kind", std::string()) != "item") continue;
        for (const Json& place : mesh["placements"]) {
            if (!place.contains("matrix") || place["matrix"].size() != 16) continue;
            LiveBase::Part part;
            part.mesh = mesh.value("mesh", std::string());
            part.matrix = place["matrix"].get<Matrix>();
            out[place.value("id", std::string())].push_back(std::move(part));
        }
    }
    return out;
}

// The name of a light marker's component without its number, as the assembly makes it.
std::string markerComponent(const Id& id)
{
    std::string out = "Light_" + id;
    for (char& c : out) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') c = '_';
    }
    return out;
}

// The lights by the id of the item or marker they belong to.
std::map<Id, std::vector<LiveLight>> lightsOf(const ExportAssembly& assembly, const Plan& plan)
{
    std::map<std::string, Id> markers;
    for (const Floor& floor : plan.floors) {
        for (const LightMarker& light : floor.lights) markers[markerComponent(light.id)] = light.id;
    }
    std::map<Id, std::vector<LiveLight>> out;
    for (const AssemblyComponent& c : assembly.components) {
        if (c.kind != AssemblyComponentKind::Light) continue;
        Id owner = c.fixture;
        if (owner.empty()) {
            const auto marker = markers.find(c.name);
            if (marker == markers.end()) continue;
            owner = marker->second;
        }
        out[owner].push_back({c.name, c.transform});
    }
    return out;
}

// The project settings as text. The export mode is left out, as in planFingerprint: a send has a mode of its own.
std::string settingsText(ProjectSettings settings)
{
    settings.exportMode = ExportMode::Single;
    return settingsToJson(settings).dump();
}

// The settings that decide how a material is written, as text. Which materials the project uses by default is no part of it.
std::string looksText(ProjectSettings settings)
{
    settings.materials = {};
    return settingsText(std::move(settings));
}

// The folder that keeps the last full send of a link.
fs::path liveFolder(const fs::path& projectFolder, std::string_view link)
{
    return linkFolder(projectFolder, link) / pathFromUtf8(kLiveFolder);
}

}

// A link takes no live changes unless it says how.
LiveReport EngineLink::live(const EngineTarget&, const std::filesystem::path&, std::stop_token) const
{
    LiveReport report;
    report.skipped = true;
    report.message = std::string(name()) + " takes no live changes.";
    return report;
}

// Keeps what a good full send delivered. base.json is written last, so a half written folder is never read.
void keepLiveBase(const fs::path& projectFolder, std::string_view link, const Project& project, const EngineLinkReport& report,
                  bool complete, LivePaintFacts paint)
{
    const fs::path folder = liveFolder(projectFolder, link);
    std::error_code ec;
    fs::remove(folder / pathFromUtf8(kLiveBase), ec);
    if (!complete || report.exported.assemblyFile.empty()) return;
    fs::create_directories(folder, ec);
    const auto copy = [&](const fs::path& from, std::string_view to) {
        std::error_code failed;
        fs::copy_file(from, folder / pathFromUtf8(to), fs::copy_options::overwrite_existing, failed);
        return !failed;
    };
    if (!copy(report.exported.assemblyFile, kLiveAssembly)) return;
    if (report.exported.partsData.empty()) fs::remove(folder / pathFromUtf8(kLiveParts), ec);
    else if (!copy(report.exported.partsData, kLiveParts)) return;
    Json base = Json::object();
    base["job_id"] = report.jobId;
    base["content_path"] = report.contentPath;
    base["settings"] = settingsText(project.settings);
    if (report.exported.shellOnly) base["shell_only"] = true;
    const fs::path paintFile = folder / pathFromUtf8(kLivePaint);
    const std::string looks = looksText(project.settings);
    if (const Json earlier = readJson(paintFile); earlier.is_object() && earlier.value("settings", std::string()) == looks) {
        // What this send wrote wins over what an earlier one did.
        paint.looks.merge(livePaintFromJson(earlier).looks);
    }
    Json painted = livePaintToJson(paint);
    painted["job_id"] = report.jobId;
    painted["settings"] = looks;
    if (!fileio::writeAtomic(paintFile, painted.dump()).ok()) return;
    if (!fileio::writeAtomic(folder / pathFromUtf8(kLivePlan), planToJson(project.plan).dump()).ok()) return;
    fileio::writeAtomic(folder / pathFromUtf8(kLiveBase), base.dump() + "\n");
}

// Looks for the file that is written last.
bool hasLiveBase(const fs::path& projectFolder, std::string_view link)
{
    std::error_code ec;
    return fs::is_regular_file(liveFolder(projectFolder, link) / pathFromUtf8(kLiveBase), ec);
}

// Reads the last full send, or hands back the one in memory while its job is the same.
std::shared_ptr<const LiveBase> readLiveBase(const fs::path& projectFolder, std::string_view link)
{
    static std::mutex lock;
    static fs::path keptFolder;
    static std::shared_ptr<const LiveBase> kept;

    const fs::path folder = liveFolder(projectFolder, link);
    const Json head = readJson(folder / pathFromUtf8(kLiveBase));
    if (!head.is_object()) return nullptr;
    const std::string job = head.value("job_id", std::string());
    const std::lock_guard<std::mutex> guard(lock);
    if (kept && keptFolder == folder && kept->jobId == job) return kept;

    PlanRead plan = planFromJson(readJson(folder / pathFromUtf8(kLivePlan)));
    const ExportAssemblyRead assembly = readExportAssembly(folder / pathFromUtf8(kLiveAssembly));
    if (!plan.status.ok() || !assembly.status.ok()) return nullptr;
    auto base = std::make_shared<LiveBase>();
    base->jobId = job;
    base->contentPath = head.value("content_path", std::string());
    base->plan = std::move(plan.plan);
    base->settings = head.value("settings", std::string());
    base->shellOnly = head.value("shell_only", false);
    base->parts = partsOf(readJson(folder / pathFromUtf8(kLiveParts)));
    base->lights = lightsOf(assembly.assembly, base->plan);
    base->meshes = assembly.assembly.meshes;
    for (const AssemblyComponent& c : assembly.assembly.components) {
        if (c.kind != AssemblyComponentKind::Light) base->components.push_back(c);
    }
    for (const AssemblyMaterial& m : assembly.assembly.materials) base->materials.insert(m.key);
    const Json paint = readJson(folder / pathFromUtf8(kLivePaint));
    if (paint.is_object() && paint.value("job_id", std::string()) == job) base->paint = livePaintFromJson(paint);
    keptFolder = folder;
    kept = base;
    return base;
}

// Compares floor by floor, then the rest of the plan as a whole.
LiveChange liveChange(const LiveBase& base, const Plan& plan)
{
    LiveChange out;
    out.baseJob = base.jobId;
    out.contentPath = base.contentPath;
    const Plan& was = base.plan;
    bool sameFloors = was.floors.size() == plan.floors.size() && !plan.ruin && !was.ruin;
    for (std::size_t i = 0; sameFloors && i < plan.floors.size(); ++i) sameFloors = was.floors[i].id == plan.floors[i].id;
    if (!sameFloors) {
        out.needsBuild = !(was == plan);
        return out;
    }
    const std::vector<double> wasLevels = floorElevations(was);
    const std::vector<double> nowLevels = floorElevations(plan);
    Plan rest = plan;
    Changes changes(base, out);
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        itemChanges(base, was.floors[i], wasLevels[i], rest.floors[i], nowLevels[i], changes, out.needsBuild);
        lightChanges(was.floors[i], wasLevels[i], rest.floors[i], nowLevels[i], changes, out.needsBuild);
    }
    out.needsBuild = out.needsBuild || !(rest == was);
    return out;
}

namespace {

// The changed meshes of the building, as the message holds them.
Json floorsJson(const LiveFloors& floors)
{
    Json json = Json::object();
    json["bundle"] = pathToUtf8(floors.bundle);
    json["moved"] = floors.moved;
    json["copied"] = floors.copied;
    json["meshes"] = Json::array();
    for (const LiveMesh& m : floors.meshes) {
        json["meshes"].push_back({{"asset", m.asset}, {"hash", m.hash}, {"slot_names", m.slotNames}, {"translucent", m.translucent}, {"panes", m.panes}});
    }
    json["swaps"] = Json::array();
    for (const LiveSwap& s : floors.swaps) {
        json["swaps"].push_back({{"mesh", s.mesh}, {"from", transformJson(s.from)}, {"to", transformJson(s.to)}, {"new", s.made}, {"keys", s.keys}, {"was_slots", s.wasSlots}, {"hide", s.hidden}});
    }
    json["added"] = Json::array();
    for (const LiveAdded& a : floors.added) {
        json["added"].push_back({{"name", a.name}, {"like_mesh", a.likeMesh}, {"like", transformJson(a.like)}, {"to", transformJson(a.to)}, {"new", a.made}, {"keys", a.keys}, {"like_tags", a.likeTags}, {"tags", a.tags}});
    }
    json["leaves"] = Json::array();
    for (const LiveLeaf& l : floors.leaves) {
        json["leaves"].push_back({{"name", l.name}, {"like", l.like}, {"from", l.from ? transformJson(*l.from) : Json()}, {"to", l.to ? transformJson(*l.to) : Json()},
                                  {"new", l.made}, {"glass_only", l.glassOnly}, {"keys", l.keys}});
    }
    return json;
}

// One painted slot or new slot, as the message holds it.
Json paintJson(const LivePaint& paint)
{
    return {{"slot", paint.slot}, {"material", paint.material}, {"entry", Json::parse(paint.entry, nullptr, false)},
            {"sent_tile", Json::array({paint.sentTile.width, paint.sentTile.height})},
            {"tile", Json::array({paint.tile.width, paint.tile.height})}};
}

}

// Writes a change as the JSON the engine's script reads.
std::string liveChangeJson(const LiveChange& change)
{
    Json json = Json::object();
    json["format"] = "plynth-live";
    json["version"] = 1;
    json["base_job"] = change.baseJob;
    json["content_path"] = change.contentPath;
    json["parts"] = Json::array();
    for (const LivePart& part : change.parts) {
        json["parts"].push_back({{"mesh", part.mesh}, {"from", transformJson(part.from)}, {"to", part.to ? transformJson(*part.to) : Json()}});
    }
    json["added"] = Json::array();
    for (const LiveCopy& copy : change.copies) {
        json["added"].push_back({{"mesh", copy.mesh}, {"like", transformJson(copy.like)}, {"to", transformJson(copy.to)}});
    }
    json["lights"] = Json::array();
    for (const LiveLight& light : change.lights) {
        json["lights"].push_back({{"name", light.name}, {"to", light.to ? transformJson(*light.to) : Json()}});
    }
    json["paint"] = Json::array();
    for (const LivePaint& paint : change.paint) json["paint"].push_back(paintJson(paint));
    if (!change.floors.empty()) {
        json["floors"] = floorsJson(change.floors);
        json["floors"]["looks"] = Json::array();
        for (const LivePaint& look : change.floors.looks) json["floors"]["looks"].push_back(paintJson(look));
    }
    return json.dump();
}

// Reads the last full send and what every later change needs of it.
void warmLiveLink(const fs::path& projectFolder, std::string_view linkId, const Project& project, const LibraryPaths& library)
{
    if (const std::shared_ptr<const LiveBase> base = readLiveBase(projectFolder, linkId)) {
        if (!base->shellOnly) warmLiveFloors(*base, projectFolder, linkId, project, library);
    }
}

// Works the change out, writes it beside the last full send and hands it to the linked editor.
LiveReport runLiveLink(const fs::path& projectFolder, std::string_view linkId, const Project& project, std::stop_token stop,
                       const std::optional<LibraryPaths>& library)
{
    const auto started = std::chrono::steady_clock::now();
    LiveReport report;
    const auto finish = [&]() {
        report.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        return report;
    };
    const EngineLink* link = findEngineLink(linkId);
    if (!link) {
        report.status = fail(ErrorCode::NotFound, "There is no engine link named " + std::string(linkId) + ".");
        return finish();
    }
    const ExportOptionsRead options = readExportOptions(projectFolder);
    const std::optional<EngineTarget> target =
        options.status.ok() ? engineLinkOptions(options.options, std::string(linkId)).target : std::nullopt;
    const std::shared_ptr<const LiveBase> base = target ? readLiveBase(projectFolder, linkId) : nullptr;
    if (!base) {
        report.skipped = true;
        report.needsBuild = true;
        report.message = "Send the building to " + std::string(link->name()) + " once before changes can show live.";
        return finish();
    }
    LiveChange change = liveChange(*base, project.plan);
    livePaint(*base, project, change);
    change.needsBuild = change.needsBuild || base->settings != settingsText(project.settings);
    if (change.needsBuild && base->shellOnly) {
        // The sent building has no inside and its walls are cut, so nothing but paint is known to it piece by piece.
        if (!change.onlyFar) change.waits = std::string(kWaitsShell);
    } else if (change.needsBuild) liveFloors(*base, projectFolder, linkId, project, library, change, stop);
    if (const VariationSettings& variation = project.settings.variation; !change.copies.empty() && variation.seed != 0 && variation.furniture) {
        // A build picks the piece by the id of the item, which a copy does not share with the one it was made from.
        change.needsBuild = true;
        change.onlyFar = false;
        if (change.waits.empty()) change.waits = std::string(kWaitsVaried);
    }
    if (stop.stop_requested()) {
        report.status = fail(ErrorCode::Cancelled, "The live change was stopped.");
        return finish();
    }
    const fs::path message = liveFolder(projectFolder, linkId) / pathFromUtf8(kLiveMessage);
    if (report.status = fileio::writeAtomic(message, liveChangeJson(change)); !report.status.ok()) return finish();
    report = link->live(*target, message, stop);
    // What the editor could not show is more than the far version.
    report.onlyFar = change.onlyFar && !report.needsBuild && !report.skipped && report.status.ok();
    report.needsBuild = report.needsBuild || change.needsBuild;
    report.waits = change.waits;
    if (report.status.ok() && !report.skipped && !change.waits.empty()) {
        report.message += (report.message.empty() ? "" : " ") + change.waits;
    }
    return finish();
}

}
