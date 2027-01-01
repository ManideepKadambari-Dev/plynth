#include "plynth/core/PartSlots.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/Rooms.h"

#include "FileIo.h"
#include "plynth/core/BuildGeometry.h"
#include "plynth/core/BuildJob.h"
#include "plynth/core/MaterialSlots.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/Project.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/Stairs.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include "plynth/core/Columns.h"

namespace plynth {

namespace {

// Keeps letters, digits and "_" and turns every other character into "_".
std::string plainName(std::string_view text)
{
    std::string out(text);
    for (char& c : out) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') c = '_';
    }
    return out;
}

// A number with at least two digits.
std::string twoDigits(int n)
{
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "%02d", n);
    return buffer;
}

// A name in plain words: "_" becomes a space.
std::string words(std::string_view name)
{
    std::string out(name);
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

// A room type in plain words with a capital letter, "guest_room" gives "Guest room".
std::string roomWords(const Room& room)
{
    std::string out = room.type && !room.type->empty() ? words(*room.type) : std::string("room");
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out + " " + room.id;
}

// Everything the entries need while they are made.
class Collector {
public:
    Collector(const std::vector<BuiltMaterial>& materials, const std::vector<BuiltObjectSlots>& objects) : objects_(objects)
    {
        for (std::size_t i = 0; i < objects.size(); ++i) index_.emplace(objects[i].object, i);
        for (const BuiltMaterial& m : materials) material_.emplace(m.name, &m);
    }

    // The built object with this name, or null.
    const BuiltObjectSlots* find(const std::string& object) const
    {
        const auto it = index_.find(object);
        return it == index_.end() ? nullptr : &objects_[it->second];
    }

    // The slots of an object without the empty ones.
    static std::vector<std::string> slotsOf(const BuiltObjectSlots& object)
    {
        std::vector<std::string> out;
        for (const std::string& s : object.slotNames) {
            if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
        }
        return out;
    }

    // The shared slot name without the material ending the build may have added (slotNameWithMaterial).
    std::string baseOf(const std::string& slot) const
    {
        const auto it = material_.find(slot);
        if (it == material_.end()) return slot;
        const std::string ending = slotNameWithMaterial("", it->second->material);
        if (slot.size() > ending.size() && slot.compare(slot.size() - ending.size(), ending.size(), ending) == 0) {
            return slot.substr(0, slot.size() - ending.size());
        }
        return slot;
    }

    // The slot of an object whose plain name is base, if it has one.
    std::optional<std::string> slotWithBase(const BuiltObjectSlots& object, std::string_view base) const
    {
        for (const std::string& s : slotsOf(object)) {
            if (s == base || baseOf(s) == base) return s;
        }
        return std::nullopt;
    }

    // Says whether a slot of the object shows a furniture material, which keeps its own slots.
    bool usesAsset(const BuiltObjectSlots& object) const
    {
        for (const std::string& s : slotsOf(object)) {
            const auto it = material_.find(s);
            if (it != material_.end() && !it->second->asset.empty()) return true;
        }
        return false;
    }

    // Marks an object as taken by a rule, so the build part rule leaves it alone.
    void claim(const std::string& object) { claimed_.insert(object); }
    bool claimed(const std::string& object) const { return claimed_.count(object) != 0; }
    const std::vector<BuiltObjectSlots>& objects() const { return objects_; }

    // Adds one part slot.
    void add(std::string name, PartKind kind, const std::string& object, PartMatch match, const Id& floor, const Id& planId,
             std::string label)
    {
        PartSlot slot;
        slot.name = std::move(name);
        slot.kind = kind;
        slot.object = object;
        slot.match = std::move(match);
        slot.floor = floor;
        slot.planId = planId;
        slot.label = std::move(label);
        const auto it = index_.find(object);
        entries_.push_back({it == index_.end() ? std::numeric_limits<std::size_t>::max() : it->second, std::move(slot)});
    }

    // The entries in object order, then name order, with repeated names (case ignored) numbered from 2.
    std::vector<PartSlot> finish()
    {
        std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
            if (a.order != b.order) return a.order < b.order;
            return a.slot.name < b.slot.name;
        });
        const auto lower = [](std::string text) {
            for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return text;
        };
        std::set<std::string> taken;
        std::vector<PartSlot> out;
        for (Entry& e : entries_) {
            std::string name = e.slot.name;
            for (int n = 2; taken.count(lower(name)) != 0; ++n) name = e.slot.name + "_" + std::to_string(n);
            taken.insert(lower(name));
            e.slot.name = std::move(name);
            out.push_back(std::move(e.slot));
        }
        return out;
    }

private:
    struct Entry {
        std::size_t order;
        PartSlot slot;
    };
    const std::vector<BuiltObjectSlots>& objects_;
    std::map<std::string, std::size_t> index_;
    std::map<std::string, const BuiltMaterial*> material_;
    std::set<std::string> claimed_;
    std::vector<Entry> entries_;
};

// The rooms each wall side looks into, in the order the wall solids list them.
using Facing = std::map<std::pair<Id, WallSide>, std::vector<Id>>;

// Works out which rooms each wall side of a floor faces.
Facing facingOf(const Floor& floor)
{
    Facing out;
    for (const WallSolid& solid : wallSolids(floor)) {
        const auto scan = [&](const WallRing& ring) {
            for (const WallEdge& e : ring.edges) {
                if (!e.side || e.room.empty()) continue;
                std::vector<Id>& rooms = out[{e.wall, *e.side}];
                if (std::find(rooms.begin(), rooms.end(), e.room) == rooms.end()) rooms.push_back(e.room);
            }
        };
        scan(solid.outline);
        for (const WallRing& hole : solid.holes) scan(hole);
    }
    return out;
}

// The words for what a wall side looks into.
std::string facingWords(const Floor& floor, const std::vector<Id>& rooms)
{
    if (rooms.empty()) return "facing outside";
    std::string out = "facing ";
    for (std::size_t i = 0; i < rooms.size(); ++i) {
        if (i > 0) out += " and ";
        const auto room = std::find_if(floor.rooms.begin(), floor.rooms.end(), [&](const Room& r) { return r.id == rooms[i]; });
        out += room == floor.rooms.end() ? rooms[i] : roomWords(*room);
    }
    return out;
}

// What an opening is, in a word.
std::string openingWord(const Opening& o)
{
    switch (o.type) {
    case OpeningType::Door: return "door";
    case OpeningType::Window: return "window";
    case OpeningType::Plain: break;
    }
    return "opening";
}

// The wall part slots of a floor: both sides of every wall and the tops.
void addWalls(Collector& c, const Floor& floor)
{
    const std::string object = floor.id + "_Walls";
    if (!c.find(object)) return;
    c.claim(object);
    const Facing facing = facingOf(floor);
    for (const Wall& wall : floor.walls) {
        if (!isSolidWall(wall)) continue;
        for (const WallSide side : {WallSide::Left, WallSide::Right}) {
            PartMatch match;
            match.wall = wall.id;
            match.side = side;
            const auto it = facing.find({wall.id, side});
            const std::string sideWord = side == WallSide::Left ? "left" : "right";
            c.add("Wall_" + plainName(wall.id) + (side == WallSide::Left ? "_Left" : "_Right"), PartKind::WallFace, object, match,
                  floor.id, wall.id,
                  "Wall " + wall.id + ", " + sideWord + " side, " + facingWords(floor, it == facing.end() ? std::vector<Id>{} : it->second));
        }
    }
    if (!anySolidWall(floor)) return;
    PartMatch top;
    top.top = true;
    c.add("WallTop_" + plainName(floor.id), PartKind::WallTop, object, top, floor.id, floor.id, "Wall tops and bottoms of " + floor.name);
}

// The threshold part slots of a floor: one for each opening and one for thresholds that name no opening.
void addThresholds(Collector& c, const Floor& floor)
{
    const std::string object = floor.id + "_Thresholds";
    if (!c.find(object)) return;
    c.claim(object);
    for (const Opening& o : floor.openings) {
        PartMatch match;
        match.opening = o.id;
        c.add("Threshold_" + plainName(o.id), PartKind::Threshold, object, match, floor.id, o.id,
              "Threshold of " + openingWord(o) + " " + o.id);
    }
    c.add("Threshold_" + plainName(floor.id), PartKind::Threshold, object, PartMatch{}, floor.id, floor.id,
          "Other thresholds of " + floor.name);
}

// The floor and ceiling of every room.
void addRooms(Collector& c, const Floor& floor)
{
    for (const Room& room : floor.rooms) {
        const std::string floorObject = floor.id + "_" + room.id + "_Floor";
        if (c.find(floorObject)) {
            c.claim(floorObject);
            c.add("Floor_" + plainName(room.id), PartKind::RoomFloor, floorObject, PartMatch{}, floor.id, room.id,
                  "Floor of " + roomWords(room));
        }
        const std::string ceilingObject = floor.id + "_" + room.id + "_Ceiling";
        if (c.find(ceilingObject)) {
            c.claim(ceilingObject);
            c.add("Ceiling_" + plainName(room.id), PartKind::RoomCeiling, ceilingObject, PartMatch{}, floor.id, room.id,
                  "Ceiling of " + roomWords(room));
        }
    }
}

// The slab above a floor: its edge, its stair well and its underside.
void addSlab(Collector& c, const Floor& floor)
{
    const std::string object = floor.id + "_Slab";
    const BuiltObjectSlots* built = c.find(object);
    if (!built) return;
    c.claim(object);
    struct Part {
        const char* base;
        const char* name;
        const char* label;
    };
    for (const Part& part : {Part{"Exterior_Wall", "SlabEdge_", "Slab edge of "}, Part{"Stair_Well", "StairWell_", "Stair well sides of "},
                             Part{"Soffit", "SlabSoffit_", "Slab underside of "}}) {
        const std::optional<std::string> slot = c.slotWithBase(*built, part.base);
        if (!slot) continue;
        PartMatch match;
        match.slot = *slot;
        c.add(part.name + plainName(floor.id), PartKind::Slab, object, match, floor.id, floor.id, part.label + floor.name);
    }
}

// Stairs and the railings and guards of stairs. A stair built from an asset keeps the asset's own slots, so it gets no
// Stair_<id>.
void addStairs(Collector& c, const Plan& plan, const Floor& floor)
{
    for (const Stair& stair : stairsOnFloor(plan, floor)) {
        const std::string object = floor.id + "_" + stair.id + "_Stair";
        if (c.find(object)) {
            c.claim(object);
            if (!stair.asset) {
                c.add("Stair_" + plainName(stair.id), PartKind::Stair, object, PartMatch{}, floor.id, stair.id,
                      "Stair " + stair.id);
            }
        }
        const std::string railing = floor.id + "_" + stair.id + "_Railing";
        if (c.find(railing)) {
            c.claim(railing);
            c.add("Railing_" + plainName(stair.id), PartKind::Railing, railing, PartMatch{}, floor.id, stair.id,
                  "Railing of stair " + stair.id);
        }
        const std::string guard = floor.id + "_" + stair.id + "_Guard";
        if (c.find(guard)) {
            c.claim(guard);
            c.add("Guard_" + plainName(stair.id), PartKind::Railing, guard, PartMatch{}, floor.id, stair.id, "Guard of stair " + stair.id);
        }
    }
}

// Railings of the plan. Each slot of the object is a part slot, the rails named Railing_<id>.
void addPlanRailings(Collector& c, const Floor& floor)
{
    for (const Railing& railing : floor.railings) {
        const std::string object = floor.id + "_" + railing.id + "_Railing";
        const BuiltObjectSlots* built = c.find(object);
        if (!built || c.claimed(object)) continue;
        c.claim(object);
        for (const std::string& slot : Collector::slotsOf(*built)) {
            const std::string base = c.baseOf(slot);
            PartMatch match;
            match.slot = slot;
            c.add(plainName(base) + "_" + plainName(railing.id), PartKind::Railing, object, match, floor.id, railing.id,
                  words(base) + " of railing " + railing.id);
        }
    }
}

// What the roof sections of a floor have, from the geometry the build uses.
struct RoofSource {
    const Plan& plan;
    std::vector<double> levels;
    std::optional<BuildPlan> built; // only made when a dormer can cut the roofs

    explicit RoofSource(const Plan& p) : plan(p), levels(floorElevations(p))
    {
        const bool dormers = std::any_of(p.floors.begin(), p.floors.end(), [](const Floor& f) { return !f.dormers.empty(); });
        if (dormers) {
            Project project;
            project.plan = p;
            built = makeBuildPlan(project, BuildAssetSource{});
        }
    }

    // The roof sections of floor i in index order.
    std::vector<RoofBuild> roofsOf(std::size_t i) const
    {
        if (built && i < built->floors.size()) return built->floors[i].roofs;
        return floorRoofs(plan, i, levels).roofs;
    }
};

// The roof part slots of a floor: one for each covering plane and one for each other part a section has.
void addRoofs(Collector& c, const Floor& floor, const std::vector<RoofBuild>& roofs)
{
    for (const RoofBuild& roof : roofs) {
        const std::string object = floor.id + "_Roof_" + twoDigits(roof.index);
        const BuiltObjectSlots* built = c.find(object);
        if (!built) continue;
        c.claim(object);
        const std::string tail = plainName(floor.id) + "_" + twoDigits(roof.index);
        const std::string where = "roof section " + twoDigits(roof.index) + " of " + floor.name;

        int plane = 0;
        for (std::size_t i = 0; i < roof.faces.size(); ++i) {
            if (roof.faces[i].part != RoofPart::Covering) continue;
            PartMatch match;
            match.roofFace = static_cast<int>(i);
            c.add("Roof_" + tail + "_" + twoDigits(plane), PartKind::Roof, object, match, floor.id, floor.id,
                  "Roof plane " + twoDigits(plane) + " of " + where);
            ++plane;
        }
        const auto has = [&](RoofPart a, std::optional<RoofPart> b = std::nullopt) {
            return std::any_of(roof.faces.begin(), roof.faces.end(),
                               [&](const RoofFace& f) { return f.part == a || (b && f.part == *b); });
        };
        struct Part {
            bool present;
            const char* base;
            const char* name;
            const char* label;
        };
        const std::string covering = roof.type == "flat" ? std::string(kFlatRoofSlot) : std::string(kRoofSlot);
        for (const Part& part : {Part{has(RoofPart::Covering), covering.c_str(), "Roof_", "Roof covering, other faces, of "},
                                 Part{has(RoofPart::Edge), "Fascia", "Fascia_", "Fascia of "},
                                 Part{has(RoofPart::Underside), "Soffit", "RoofSoffit_", "Roof underside of "},
                                 Part{has(RoofPart::Gable, RoofPart::Parapet), "Exterior_Wall", "Gable_", "Gables and parapets of "},
                                 Part{has(RoofPart::Glazing), "Glass", "Glazing_", "Roof glazing of "}}) {
            if (!part.present) continue;
            const std::optional<std::string> slot = c.slotWithBase(*built, part.base);
            if (!slot) continue;
            PartMatch match;
            match.slot = *slot;
            c.add(part.name + tail, PartKind::Roof, object, match, floor.id, floor.id, part.label + where);
        }
    }
}

// The trim of a floor.
void addTrim(Collector& c, const Floor& floor)
{
    for (const char* kind : {"Skirting", "Cornice", "Casing", "Sill"}) {
        const std::string object = floor.id + "_" + kind;
        if (!c.find(object)) continue;
        c.claim(object);
        c.add(std::string(kind) + "_" + plainName(floor.id), PartKind::Trim, object, PartMatch{}, floor.id, floor.id,
              std::string(kind) + " of " + floor.name);
    }
}

// The fill of every opening: one part slot for each slot of its object (door leaf, frame, glass, handle).
void addFills(Collector& c, const Floor& floor)
{
    for (const Opening& o : floor.openings) {
        const std::string prefix = floor.id + "_" + o.id + "_";
        for (const BuiltObjectSlots& built : c.objects()) {
            if (c.claimed(built.object) || built.object.compare(0, prefix.size(), prefix) != 0) continue;
            c.claim(built.object);
            for (const std::string& slot : Collector::slotsOf(built)) {
                const std::string base = c.baseOf(slot);
                PartMatch match;
                match.slot = slot;
                c.add(plainName(base) + "_" + plainName(o.id), PartKind::Fill, built.object, match, floor.id, o.id,
                      words(base) + " of " + openingWord(o) + " " + o.id);
            }
        }
    }
}

// The object names of the generator items of a plan, which keep their own slots.
std::set<std::string> generatorObjects(const Plan& plan)
{
    std::set<std::string> out;
    for (const Floor& floor : plan.floors) {
        for (const Item& item : floor.items) {
            if (item.generator) out.insert(item.generator->name + "_" + item.id);
        }
    }
    return out;
}

// Says whether a built object is a copy of a catalog asset put on a part (PartAssets.h), named
// <floor>_<part>_<Role>_<NN>, where the part has that role and an asset on it.
bool isPartAssetCopy(const Plan& plan, const std::string& object)
{
    const std::size_t last = object.rfind('_');
    if (last == std::string::npos || last + 1 >= object.size()) return false;
    for (std::size_t i = last + 1; i < object.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(object[i]))) return false;
    }
    if (last == 0) return false;
    const std::size_t roleAt = object.rfind('_', last - 1);
    if (roleAt == std::string::npos) return false;
    const std::string word = object.substr(roleAt + 1, last - roleAt - 1);
    std::vector<std::string> prefixes{"Site_"};
    for (const Floor& f : plan.floors) prefixes.push_back(f.id + "_");
    for (const std::string& prefix : prefixes) {
        if (object.compare(0, prefix.size(), prefix) != 0 || roleAt <= prefix.size()) continue;
        const std::string part = object.substr(prefix.size(), roleAt - prefix.size());
        for (const PartAssetRoleOf& role : partAssetRolesFor(plan, part)) {
            if (partAssetRoleWord(role.role.role) != word) continue;
            const std::optional<PartAsset>* field = partAssetField(plan, part, role.role.role);
            if (field && field->has_value()) return true;
        }
    }
    return false;
}

// Copies of catalog assets put on parts keep the asset's own slots, like an item, so they get no part slot.
void addPartAssets(Collector& c, const Plan& plan)
{
    for (const BuiltObjectSlots& built : c.objects()) {
        if (!c.claimed(built.object) && isPartAssetCopy(plan, built.object)) c.claim(built.object);
    }
}

// Every other built object is a build part (deck, canopy, site and so on), one part slot per slot it uses.
void addBuildParts(Collector& c, const Plan& plan)
{
    const std::set<std::string> generators = generatorObjects(plan);
    std::set<std::string> plainGenerators;
    for (const std::string& g : generators) plainGenerators.insert(plainName(g));
    for (const BuiltObjectSlots& built : c.objects()) {
        if (c.claimed(built.object)) continue;
        if (generators.count(built.object) != 0 || plainGenerators.count(plainName(built.object)) != 0) continue;
        if (c.usesAsset(built)) continue;
        Id floor;
        for (const Floor& f : plan.floors) {
            if (built.object.compare(0, f.id.size() + 1, f.id + "_") == 0) floor = f.id;
        }
        for (const std::string& slot : Collector::slotsOf(built)) {
            const std::string base = c.baseOf(slot);
            PartMatch match;
            match.slot = slot;
            c.add(plainName(base) + "_" + plainName(built.object), PartKind::BuildPart, built.object, match, floor, built.object,
                  words(base) + " of " + built.object);
        }
    }
}

}

// The words of a part kind in files.
std::string_view partKindName(PartKind kind)
{
    switch (kind) {
    case PartKind::WallFace: return "wall_face";
    case PartKind::WallTop: return "wall_top";
    case PartKind::Threshold: return "threshold";
    case PartKind::Fill: return "fill";
    case PartKind::RoomFloor: return "room_floor";
    case PartKind::RoomCeiling: return "room_ceiling";
    case PartKind::Slab: return "slab";
    case PartKind::Stair: return "stair";
    case PartKind::Railing: return "railing";
    case PartKind::Roof: return "roof";
    case PartKind::Trim: return "trim";
    case PartKind::BuildPart: return "build_part";
    }
    return "build_part";
}

// The part kind with this name, or empty.
std::optional<PartKind> partKindFromName(std::string_view name)
{
    for (const PartKind kind : {PartKind::WallFace, PartKind::WallTop, PartKind::Threshold, PartKind::Fill, PartKind::RoomFloor,
                                PartKind::RoomCeiling, PartKind::Slab, PartKind::Stair, PartKind::Railing, PartKind::Roof,
                                PartKind::Trim, PartKind::BuildPart}) {
        if (partKindName(kind) == name) return kind;
    }
    return std::nullopt;
}

// The text with odd characters turned into "_".
std::string plainSlotName(std::string_view text)
{
    return plainName(text);
}

// Writes build/part-slots.json.
Status writeBuiltSlots(const std::filesystem::path& projectFolder, const BuiltSlots& slots)
{
    Json materials = Json::array();
    for (const BuiltMaterial& m : slots.materials) {
        materials.push_back(Json{{"slot", m.name},
                                 {"material", m.material.empty() ? Json(nullptr) : Json(m.material)},
                                 {"surface", m.surface.empty() ? Json(nullptr) : Json(m.surface)}});
    }
    Json objects = Json::array();
    for (const BuiltObjectSlots& o : slots.objects) objects.push_back(Json{{"object", o.object}, {"slots", o.slotNames}});
    const Json json{{"format", std::string(kBuiltSlotsFormat)}, {"version", kBuiltSlotsVersion}, {"materials", std::move(materials)}, {"objects", std::move(objects)}};
    return fileio::writeAtomic(buildFolder(projectFolder) / pathFromUtf8(kBuiltSlotsFileName),
                               json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
}

// Reads build/part-slots.json.
std::optional<BuiltSlots> readBuiltSlots(const std::filesystem::path& projectFolder)
{
    std::ifstream in(buildFolder(projectFolder) / pathFromUtf8(kBuiltSlotsFileName), std::ios::binary);
    if (!in) return std::nullopt;
    const Json json = Json::parse(in, nullptr, false);
    if (!json.is_object() || json.value("format", std::string()) != kBuiltSlotsFormat || !json.contains("version") ||
        json["version"] != kBuiltSlotsVersion) {
        return std::nullopt;
    }
    BuiltSlots out;
    try {
        const auto text = [](const Json& value) { return value.is_null() ? std::string() : value.get<std::string>(); };
        for (const Json& m : json.at("materials")) {
            BuiltMaterial material;
            material.name = m.at("slot").get<std::string>();
            material.material = text(m.at("material"));
            material.surface = text(m.at("surface"));
            out.materials.push_back(std::move(material));
        }
        for (const Json& o : json.at("objects")) {
            out.objects.push_back({o.at("object").get<std::string>(), o.at("slots").get<std::vector<std::string>>()});
        }
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
    return out;
}

// The part slots a build of this plan can place textures on.
std::vector<PartSlot> buildPartSlots(const Plan& plan, const std::filesystem::path& projectFolder)
{
    std::vector<BuiltMaterial> materials;
    std::vector<BuiltObjectSlots> objects;
    if (std::optional<BuiltSlots> built = readBuiltSlots(projectFolder)) {
        materials = std::move(built->materials);
        objects = std::move(built->objects);
    } else if (const BuiltMaterialsRead last = readBuiltMaterials(projectFolder); last.status.ok()) {
        materials = last.materials;
        objects = last.objects;
    }
    std::set<std::string> known;
    for (const BuiltObjectSlots& o : objects) known.insert(o.object);
    const auto expect = [&](const std::string& object) {
        if (known.insert(object).second) objects.push_back(BuiltObjectSlots{object, {}});
    };
    const std::vector<double> levels = floorElevations(plan);
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        const Floor& floor = plan.floors[i];
        if (anySolidWall(floor)) expect(floor.id + "_Walls");
        if (!floor.openings.empty()) expect(floor.id + "_Thresholds");
        for (const Room& room : floor.rooms) {
            expect(floor.id + "_" + room.id + "_Floor");
            expect(floor.id + "_" + room.id + "_Ceiling");
        }
        for (const Stair& stair : stairsOnFloor(plan, floor)) {
            if (!stair.asset) expect(floor.id + "_" + stair.id + "_Stair");
        }
        for (const RoofBuild& roof : floorRoofs(plan, i, levels).roofs) expect(floor.id + "_Roof_" + twoDigits(roof.index));
        for (const char* kind : {"Skirting", "Cornice", "Casing", "Sill"}) expect(floor.id + "_" + kind);
    }
    return partSlots(plan, materials, objects);
}

// The match of one part slot in job form.
Json partMatchToJob(const PartMatch& match)
{
    Json out = Json::object();
    if (!match.wall.empty()) out["wall"] = match.wall;
    if (match.side) out["side"] = std::string(wallSideName(*match.side));
    if (match.top) out["top"] = true;
    if (!match.opening.empty()) out["opening"] = match.opening;
    if (match.roofFace) out["roof_face"] = *match.roofFace;
    if (!match.slot.empty()) out["slot"] = match.slot;
    return out;
}

// The part slots of a built project.
std::vector<PartSlot> partSlots(const Plan& builtPlan, const std::vector<BuiltMaterial>& materials,
                                const std::vector<BuiltObjectSlots>& objects)
{
    Collector collector(materials, objects);
    const FloorFootprintScope footprints(builtPlan);
    const RoofSource roofSource(builtPlan);
    for (std::size_t i = 0; i < builtPlan.floors.size(); ++i) {
        const Floor& floor = builtPlan.floors[i];
        const RoomShapeScope roomShapes(floor);
        addWalls(collector, floor);
        addThresholds(collector, floor);
        addRooms(collector, floor);
        addSlab(collector, floor);
        addStairs(collector, builtPlan, floor);
        addPlanRailings(collector, floor);
        addRoofs(collector, floor, roofSource.roofsOf(i));
        addTrim(collector, floor);
    }
    for (const Floor& floor : builtPlan.floors) addFills(collector, floor);
    addPartAssets(collector, builtPlan);
    addBuildParts(collector, builtPlan);
    return collector.finish();
}

// The export job's part slot list.
Json partSlotsToJob(const std::vector<PartSlot>& slots)
{
    Json list = Json::array();
    for (const PartSlot& slot : slots) {
        list.push_back(Json{{"name", slot.name}, {"object", slot.object}, {"match", partMatchToJob(slot.match)}});
    }
    return list;
}

}
