#include "LivePaint.h"

#include "../native/KeptWork.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/MaterialSlots.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/catalog/MaterialCatalog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <set>

namespace plynth {

namespace {

namespace fs = std::filesystem;

// The places a surface can take its material from, as the first part of a source's text. The id follows after ":".
constexpr std::string_view kWallInside = "wall_inside";
constexpr std::string_view kWallOutside = "wall_outside";
constexpr std::string_view kRoomWall = "room_wall";
constexpr std::string_view kRoomFloor = "room_floor";
constexpr std::string_view kRoomCeiling = "room_ceiling";
constexpr std::string_view kDefault = "default";

// The project defaults whose change can go live.
constexpr std::array<Surface, 4> kLiveDefaults{Surface::WallInside, Surface::WallOutside, Surface::Floor, Surface::Ceiling};

// Two tile sizes closer than this are the same.
constexpr double kSameTile = 1e-6;

// The text of a source.
std::string sourceText(std::string_view kind, std::string_view id)
{
    return std::string(kind) + ":" + std::string(id);
}

// Gives every surface that can be painted a made up material of its own, and keeps what each one stands for.
Project withMarks(Project project, std::map<std::string, std::string>& sources)
{
    const auto mark = [&](std::optional<std::string>& material, std::string_view kind, std::string_view id) {
        material = "livepaint" + std::to_string(sources.size() + 1);
        sources.emplace(*material, sourceText(kind, id));
    };
    for (const Surface surface : kLiveDefaults) {
        std::optional<std::string> material;
        mark(material, kDefault, surfaceName(surface));
        setMaterialDefault(project.settings.materials, surface, material);
    }
    for (Floor& floor : project.plan.floors) {
        for (Wall& wall : floor.walls) {
            mark(wall.materialOutside, kWallOutside, wall.id);
            if (wall.materialInside) mark(wall.materialInside, kWallInside, wall.id);
        }
        for (Room& room : floor.rooms) {
            mark(room.wallMaterial, kRoomWall, room.id);
            mark(room.floorMaterial, kRoomFloor, room.id);
            mark(room.ceilingMaterial, kRoomCeiling, room.id);
        }
    }
    return project;
}

// Looks up what a source shows in a project.
class Painted {
public:
    explicit Painted(const Project& project) : project_(project)
    {
        for (const Floor& floor : project.plan.floors) {
            for (const Wall& wall : floor.walls) walls_.emplace(wall.id, &wall);
            for (const Room& room : floor.rooms) rooms_.emplace(room.id, &room);
        }
    }

    // The material id, empty for the plain look. Nothing when the project does not have the wall or room.
    std::optional<std::string> at(const std::string& source) const
    {
        const std::size_t colon = source.find(':');
        if (colon == std::string::npos) return std::nullopt;
        const std::string_view kind = std::string_view(source).substr(0, colon);
        const std::string id = source.substr(colon + 1);
        if (kind == kDefault) {
            const std::optional<Surface> surface = surfaceFromName(id);
            return surface ? std::optional<std::string>(orDefault(std::nullopt, *surface)) : std::nullopt;
        }
        if (kind == kWallInside || kind == kWallOutside) {
            const auto wall = walls_.find(id);
            if (wall == walls_.end()) return std::nullopt;
            // A wall that no longer names a material shows that of its room, which the source does not say.
            if (kind == kWallInside) return wall->second->materialInside;
            return orDefault(wall->second->materialOutside, Surface::WallOutside);
        }
        const auto room = rooms_.find(id);
        if (room == rooms_.end()) return std::nullopt;
        if (kind == kRoomWall) return orDefault(room->second->wallMaterial, Surface::WallInside);
        if (kind == kRoomFloor) return orDefault(room->second->floorMaterial, Surface::Floor);
        if (kind == kRoomCeiling) return orDefault(room->second->ceilingMaterial, Surface::Ceiling);
        return std::nullopt;
    }

private:
    // A surface's own material, else the project default.
    std::string orDefault(const std::optional<std::string>& own, Surface surface) const
    {
        return own ? *own : materialDefault(project_.settings.materials, surface).value_or(std::string());
    }

    const Project& project_;
    std::map<std::string, const Wall*> walls_;
    std::map<std::string, const Room*> rooms_;
};

// The one material every source of a slot shows. Nothing when they differ or one is not known.
std::optional<std::string> onlyMaterial(const LiveSlot& slot, const Painted& painted)
{
    std::optional<std::string> found;
    for (const std::string& source : slot.sources) {
        const std::optional<std::string> material = painted.at(source);
        if (!material || (found && *found != *material)) return std::nullopt;
        found = material;
    }
    return found;
}

// A plan with the paint of the one that was sent, where both have the wall or the room.
Plan withPaintOf(Plan plan, const Plan& was)
{
    std::map<Id, const Wall*> walls;
    std::map<Id, const Room*> rooms;
    for (const Floor& floor : was.floors) {
        for (const Wall& wall : floor.walls) walls.emplace(wall.id, &wall);
        for (const Room& room : floor.rooms) rooms.emplace(room.id, &room);
    }
    for (Floor& floor : plan.floors) {
        for (Wall& wall : floor.walls) {
            const auto old = walls.find(wall.id);
            if (old == walls.end()) continue;
            wall.materialInside = old->second->materialInside;
            wall.materialOutside = old->second->materialOutside;
        }
        for (Room& room : floor.rooms) {
            const auto old = rooms.find(room.id);
            if (old == rooms.end()) continue;
            room.wallMaterial = old->second->wallMaterial;
            room.floorMaterial = old->second->floorMaterial;
            room.ceilingMaterial = old->second->ceilingMaterial;
        }
    }
    return plan;
}

// The slots of the walls that began or stopped naming an inside material of their own, whose faces then follow another
// source than the one that was worked out for the send. An empty name stands for every slot, for a wall no room lists.
std::set<std::string> unsureSlots(const Plan& was, const Plan& now)
{
    std::map<Id, bool> named;
    for (const Floor& floor : now.floors) {
        for (const Wall& wall : floor.walls) named[wall.id] = wall.materialInside.has_value();
    }
    std::set<std::string> out;
    for (const Floor& floor : was.floors) {
        for (const Wall& wall : floor.walls) {
            const auto found = named.find(wall.id);
            if (found == named.end() || found->second == wall.materialInside.has_value()) continue;
            bool listed = false;
            for (const Room& room : floor.rooms) {
                if (std::find(room.walls.begin(), room.walls.end(), wall.id) == room.walls.end()) continue;
                out.insert(roomSlotLabel(room) + "_Wall");
                listed = true;
            }
            if (!listed) out.insert(std::string());
        }
    }
    return out;
}

// Says whether two tile sizes are the same.
bool sameTile(const TileSize& a, const TileSize& b)
{
    return std::abs(a.width - b.width) < kSameTile && std::abs(a.height - b.height) < kSameTile;
}

// Says whether the coordinates of a slot can be corrected from one material's tile size to another's.
bool canRetile(const LiveLook& from, const LiveLook& to, const Plan& plan)
{
    if (from.placement != to.placement) return false;
    if (sameTile(from.tile, to.tile)) return true;
    const auto square = [](const TileSize& t) { return t.width > 0.0 && std::abs(t.width - t.height) < kSameTile; };
    if (!square(from.tile) || !square(to.tile)) return false;
    // A surface with a tile size of its own does not follow its material's.
    return std::none_of(plan.surfaceUvs.begin(), plan.surfaceUvs.end(), [](const SurfaceUv& uv) { return uv.tileSize.has_value(); });
}

// Says whether a key of the materials file is that of a wall, floor or ceiling slot, or of one shared by materials.
bool isSurfaceKey(const std::string& key, const std::vector<LiveSlot>& slots)
{
    return std::any_of(slots.begin(), slots.end(), [&](const LiveSlot& slot) { return key == slot.key || key.starts_with(slot.key + "_"); });
}

}

// The seed only counts when it may change materials.
bool picksMaterials(const VariationSettings& variation)
{
    return variation.seed != 0 && variation.materials;
}

// Compares the size and time of each file.
bool sameFiles(const LiveLook& look)
{
    return std::all_of(look.files.begin(), look.files.end(), [](const auto& file) {
        return keptwork::markText(keptwork::markOf(pathFromUtf8(file.first))) == file.second;
    });
}

// Only an opaque material may go live.
Json entryFor(const LiveLook& look, const std::string& slot)
{
    Json entry = Json::parse(look.entry, nullptr, false);
    if (!entry.is_object() || entry.value("blend", std::string()) != "opaque") return nullptr;
    entry["key"] = slot;
    entry["name"] = slot;
    return entry;
}

// Builds the plan once with the made up materials, and reads from its slot table which of them meet in each slot.
std::vector<LiveSlot> liveSlots(const Project& project)
{
    if (project.plan.ruin || picksMaterials(project.settings.variation)) return {};
    std::map<std::string, std::string> sources;
    const Project marked = withMarks(project, sources);
    const BuildPlan plan = makeBuildPlan(marked, BuildAssetSource{}, [](std::string_view id) {
        BuildMaterialState state;
        state.material.id = std::string(id);
        return std::optional<BuildMaterialState>(std::move(state));
    });
    std::map<std::string, LiveSlot> found;
    std::set<std::string> mixed;
    for (const BuildSlot& slot : plan.materialSlots) {
        std::string key = slot.name;
        if (const std::string ending = slotNameWithMaterial("", slot.material); key.size() > ending.size() && key.ends_with(ending)) {
            key.resize(key.size() - ending.size());
        }
        const auto source = sources.find(slot.material);
        if (source == sources.end()) {
            mixed.insert(key);
            continue;
        }
        LiveSlot& out = found[key];
        out.key = key;
        out.sources.push_back(source->second);
    }
    std::vector<LiveSlot> out;
    for (auto& [key, slot] : found) {
        slot.mixed = mixed.count(key) > 0;
        out.push_back(std::move(slot));
    }
    return out;
}

// Reads the sent materials file beside the library for the slots and the looks of the materials.
LivePaintFacts livePaintFacts(const Project& project, const fs::path& materialsFile, const std::optional<LibraryPaths>& library)
{
    LivePaintFacts out;
    std::ifstream in(materialsFile, std::ios::binary);
    const Json doc = in ? Json::parse(in, nullptr, false) : Json();
    if (!library || !doc.is_object() || !doc.contains("materials")) return out;
    Status opened;
    const std::unique_ptr<MaterialCatalog> catalog = MaterialCatalog::open(*library, opened);
    if (!catalog) return out;
    out.slotList = liveSlots(project);
    const BuildMaterialSource source = buildMaterialSourceFor(*catalog);
    const ExportBudget& budget = project.settings.budget;
    const bool partLimits = budget.smallItemTextureSize || !budget.partTextures.sizes.empty();
    std::set<std::string> fromSurface;
    for (const Json& entry : doc["materials"]) {
        if (!entry.is_object()) continue;
        const auto text = [&](const char* name) {
            const auto at = entry.find(name);
            return at != entry.end() && at->is_string() ? at->get<std::string>() : std::string();
        };
        const std::string key = text("key");
        const std::string id = text("material");
        if (id.empty() || !text("asset").empty() || entry.contains("library")) continue;
        out.shown[key] = id;
        // The pictures of a material only parts show may be smaller than those of a wall.
        const bool surface = isSurfaceKey(key, out.slotList);
        if ((partLimits && !surface) || fromSurface.count(id)) continue;
        const std::optional<BuildMaterialState> state = source(id);
        if (!state || state->broken) continue;
        if (surface) fromSurface.insert(id);
        LiveLook look;
        look.entry = entry.dump();
        look.tile = state->material.tileSize;
        look.placement = Json{{"offset", state->material.uvOffset ? Json(*state->material.uvOffset) : Json()},
                              {"rotation", state->material.uvRotation.value_or(0.0)}}.dump();
        const BuildMaterial& m = state->material;
        std::vector<fs::path> files{m.baseColor, m.normal, m.roughness, m.metallic, m.opacity, m.occlusion};
        for (const auto& extra : m.extraMaps) files.push_back(extra.second);
        for (const fs::path& file : files) {
            if (!file.empty()) look.files[pathToUtf8(file)] = keptwork::markText(keptwork::markOf(file));
        }
        out.looks[id] = std::move(look);
    }
    return out;
}

// Writes the facts as JSON.
Json livePaintToJson(const LivePaintFacts& facts)
{
    Json json = Json::object();
    json["slots"] = Json::array();
    for (const LiveSlot& slot : facts.slotList) json["slots"].push_back({{"key", slot.key}, {"sources", slot.sources}, {"mixed", slot.mixed}});
    json["shown"] = facts.shown;
    json["looks"] = Json::object();
    for (const auto& [id, look] : facts.looks) {
        json["looks"][id] = {{"entry", look.entry}, {"tile", Json::array({look.tile.width, look.tile.height})},
                             {"placement", look.placement}, {"files", look.files}};
    }
    return json;
}

// Reads the facts back. Anything broken gives none, so no paint goes live.
LivePaintFacts livePaintFromJson(const Json& json)
{
    LivePaintFacts out;
    try {
        for (const Json& slot : json.at("slots")) {
            out.slotList.push_back({slot.at("key").get<std::string>(), slot.at("sources").get<std::vector<std::string>>(), slot.at("mixed").get<bool>()});
        }
        out.shown = json.at("shown").get<std::map<std::string, std::string>>();
        for (const auto& [id, look] : json.at("looks").items()) {
            LiveLook& made = out.looks[id];
            made.entry = look.at("entry").get<std::string>();
            made.tile = {look.at("tile").at(0).get<double>(), look.at("tile").at(1).get<double>()};
            made.placement = look.at("placement").get<std::string>();
            made.files = look.at("files").get<std::map<std::string, std::string>>();
        }
    } catch (const Json::exception&) {
        return {};
    }
    return out;
}

// Gives each source of a painted slot the material it had. A wall or room that followed the project default then may follow
// another one now, so the looks are compared after and named outright where they still differ.
std::optional<Project> withoutShownPaint(const LiveBase& base, const Project& sent, Project project, const LiveChange& change)
{
    std::set<std::string> sources;
    for (const LivePaint& paint : change.paint) {
        for (const LiveSlot& slot : base.paint.slotList) {
            if (slot.key == paint.slot) sources.insert(slot.sources.begin(), slot.sources.end());
        }
    }
    const Painted before(sent);
    std::map<Id, const Wall*> walls;
    std::map<Id, const Room*> rooms;
    for (const Floor& floor : sent.plan.floors) {
        for (const Wall& wall : floor.walls) walls.emplace(wall.id, &wall);
        for (const Room& room : floor.rooms) rooms.emplace(room.id, &room);
    }
    for (const Surface surface : kLiveDefaults) {
        if (!sources.count(sourceText(kDefault, surfaceName(surface)))) continue;
        setMaterialDefault(project.settings.materials, surface, materialDefault(sent.settings.materials, surface));
    }
    for (const bool outright : {false, true}) {
        const Project now = project;
        const Painted shown(now);
        bool same = true;
        const auto put = [&](std::optional<std::string>& material, const std::optional<std::string>& was, std::string_view kind, const Id& id) {
            const std::string source = sourceText(kind, id);
            if (!sources.count(source) || shown.at(source) == before.at(source)) return;
            same = false;
            material = outright ? before.at(source) : was;
        };
        for (Floor& floor : project.plan.floors) {
            for (Wall& wall : floor.walls) {
                const auto was = walls.find(wall.id);
                if (was == walls.end()) continue;
                put(wall.materialInside, was->second->materialInside, kWallInside, wall.id);
                put(wall.materialOutside, was->second->materialOutside, kWallOutside, wall.id);
            }
            for (Room& room : floor.rooms) {
                const auto was = rooms.find(room.id);
                if (was == rooms.end()) continue;
                put(room.wallMaterial, was->second->wallMaterial, kRoomWall, room.id);
                put(room.floorMaterial, was->second->floorMaterial, kRoomFloor, room.id);
                put(room.ceilingMaterial, was->second->ceilingMaterial, kRoomCeiling, room.id);
            }
        }
        if (same) return project;
    }
    const Painted shown(project);
    for (const std::string& source : sources) {
        const std::optional<std::string> is = shown.at(source);
        if (is && is != before.at(source)) return std::nullopt;
    }
    return project;
}

// Compares the one material each slot showed at the send with the one it shows now.
void livePaint(const LiveBase& base, const Project& project, LiveChange& out)
{
    const SettingsRead sent = settingsFromJson(Json::parse(base.settings, nullptr, false));
    if (!sent.status.ok()) return;
    const Plan unpainted = withPaintOf(project.plan, base.plan);
    ProjectSettings settings = project.settings;
    settings.exportMode = sent.settings.exportMode;
    for (const Surface surface : kLiveDefaults) {
        setMaterialDefault(settings.materials, surface, materialDefault(sent.settings.materials, surface));
    }
    const bool repainted = !(unpainted == project.plan) || !(settings.materials == project.settings.materials);
    if (!repainted) return;
    out.needsBuild = true;
    if (project.plan.ruin || base.plan.ruin || picksMaterials(project.settings.variation) || picksMaterials(sent.settings.variation)) return;

    const Project was{sent.settings, base.plan};
    const Painted before(was);
    const Painted after(project);
    const std::set<std::string> unsure = unsureSlots(base.plan, project.plan);
    bool all = unsure.empty();
    for (const LiveSlot& slot : base.paint.slotList) {
        const bool changed = std::any_of(slot.sources.begin(), slot.sources.end(),
                                         [&](const std::string& source) { return before.at(source) != after.at(source); });
        if (!changed) continue;
        const std::optional<std::string> from = onlyMaterial(slot, before);
        const std::optional<std::string> to = onlyMaterial(slot, after);
        const auto shown = base.paint.shown.find(slot.key);
        const auto old = from ? base.paint.looks.find(*from) : base.paint.looks.end();
        const auto made = to ? base.paint.looks.find(*to) : base.paint.looks.end();
        if (!slot.mixed && from && to && *from == *to) continue;
        const bool known = !slot.mixed && !unsure.count(slot.key) && !unsure.count(std::string()) && shown != base.paint.shown.end() && from && shown->second == *from &&
                           old != base.paint.looks.end() && made != base.paint.looks.end();
        if (!known || !canRetile(old->second, made->second, base.plan) || !sameFiles(made->second) ||
            entryFor(old->second, slot.key).is_null()) {
            all = false;
            continue;
        }
        const Json entry = entryFor(made->second, slot.key);
        if (entry.is_null()) {
            all = false;
            continue;
        }
        out.paint.push_back({slot.key, *to, entry.dump(), old->second.tile, made->second.tile});
    }
    out.onlyFar = all && !out.paint.empty() && settings == sent.settings && !liveChange(base, unpainted).needsBuild;
}

}
