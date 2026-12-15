#include "plynth/core/InteriorStyles.h"

#include "FileIo.h"
#include "InteriorStyleLinks.h"
#include "commands/CommandSupport.h"
#include "plynth/core/CeilingFixtures.h"
#include "plynth/core/Facade.h"
#include "plynth/core/Library.h"
#include "plynth/core/LookSettings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/Samples.h"
#include "plynth/core/Ruins.h"
#include "plynth/core/TrimProfiles.h"
#include "plynth/core/commands/ItemCommands.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr TrimKind kTrimKinds[] = {TrimKind::Skirting, TrimKind::Cornice, TrimKind::Casing, TrimKind::Sill,
                                   TrimKind::Railing};
constexpr std::size_t kMaxNameLength = 64;
constexpr std::size_t kMaxDescriptionLength = 400;
constexpr double kMaxLightLevel = 4.0;

// The window fills only interior styles put on. A style with an empty window fill takes these off again and leaves
// a fill the user chose (a glass wall, a shop front) alone.
constexpr std::string_view kStyleOnlyFills[] = {"boarded"};

// Says whether text is a well formed lower case name: letters a to z, digits and "_", starting with a letter,
// at most 64 characters.
bool lowerName(std::string_view name)
{
    if (name.empty() || name.size() > 64 || name.front() < 'a' || name.front() > 'z') return false;
    for (char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

// The number of characters in UTF-8 text.
std::size_t characters(std::string_view text)
{
    std::size_t n = 0;
    for (char c : text) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
    }
    return n;
}

// Says whether a number is finite and between low and high.
bool within(double value, double low, double high)
{
    return std::isfinite(value) && value >= low && value <= high;
}

// An InvalidValue status.
Status invalid(std::string message)
{
    return fail(ErrorCode::InvalidValue, std::move(message));
}

// The trim settings a style's trim entries give when put on the defaults.
TrimSettings trimWith(const TrimSettings& base, const std::vector<StyleTrimEntry>& entries)
{
    TrimSettings trim = base;
    for (const StyleTrimEntry& e : entries) {
        TrimStyle& s = trimStyle(trim, e.kind);
        if (e.trim.enabled) s.enabled = *e.trim.enabled;
        if (e.trim.profile) s.profile = *e.trim.profile;
        if (e.trim.height) s.height = *e.trim.height;
        if (e.trim.depth) s.depth = *e.trim.depth;
    }
    return trim;
}

// Says whether a layout is one fixture sets know.
bool knownLayout(std::string_view layout)
{
    return layout == "grid" || layout == "edge" || layout == "count" || layout == "point";
}

// Checks the false ceiling a style puts in its rooms.
Status checkStyleCeiling(const FalseCeiling& c)
{
    if (!lowerName(c.style)) return invalid("The false ceiling style must be a well formed lower case name.");
    if (!std::isfinite(c.drop) || c.drop <= 0.0) return invalid("The false ceiling drop must be above 0 metres.");
    if (!std::isfinite(c.border) || c.border < 0.0) return invalid("The false ceiling border must be 0 metres or more.");
    if (!std::isfinite(c.step) || c.step < 0.0) return invalid("The false ceiling step must be 0 metres or more.");
    if (!std::isfinite(c.cofferSize) || c.cofferSize <= 0.0) return invalid("The coffer size must be above 0 metres.");
    if (c.material && !detail::isMaterialName(*c.material)) {
        return invalid("The false ceiling material must use letters, digits, \"_\" and \"-\" and have at most 128 characters.");
    }
    if (c.asset) return invalid("A style's false ceiling cannot name an asset. Swap the asset on the room afterwards.");
    return {};
}

// A refused style file.
InteriorStyleParse refused(std::string message, std::string where = {})
{
    InteriorStyleParse r;
    r.status = fail(ErrorCode::BadFile, std::move(message), std::move(where));
    return r;
}

// Says whether every key of an object is in the list, naming the first that is not.
bool onlyKeys(const nlohmann::json& object, std::initializer_list<const char*> keys, std::string& bad)
{
    for (auto it = object.begin(); it != object.end(); ++it) {
        bool known = false;
        for (const char* key : keys) known = known || it.key() == key;
        if (!known) {
            bad = it.key();
            return false;
        }
    }
    return true;
}

// Reads an optional bool, number or text field. False when it is there with the wrong type.
bool readOptional(const nlohmann::json& object, const char* key, std::optional<bool>& out)
{
    auto it = object.find(key);
    if (it == object.end()) return true;
    if (!it->is_boolean()) return false;
    out = it->get<bool>();
    return true;
}

bool readOptional(const nlohmann::json& object, const char* key, std::optional<double>& out)
{
    auto it = object.find(key);
    if (it == object.end()) return true;
    if (!it->is_number()) return false;
    out = it->get<double>();
    return true;
}

bool readOptional(const nlohmann::json& object, const char* key, std::optional<std::string>& out)
{
    auto it = object.find(key);
    if (it == object.end()) return true;
    if (!it->is_string()) return false;
    out = it->get<std::string>();
    return true;
}

// Reads a field that keeps its default when it is left out. False when it is there with the wrong type.
template <typename T>
bool readValue(const nlohmann::json& object, const char* key, T& out)
{
    std::optional<T> v;
    if (!readOptional(object, key, v)) return false;
    if (v) out = *v;
    return true;
}

// Writes an optional into an object when it is set.
template <typename T>
void put(nlohmann::ordered_json& object, const char* key, const std::optional<T>& value)
{
    if (value) object[key] = *value;
}

// Adds the styles of one folder to a list, marking them as samples or not.
void readFolderInto(InteriorStyleList& list, const fs::path& folder, bool sample)
{
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) return;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc)) continue;
        const std::string name = it->path().filename().string();
        if (name.size() > kInteriorStyleFileSuffix.size() &&
            name.compare(name.size() - kInteriorStyleFileSuffix.size(), kInteriorStyleFileSuffix.size(), kInteriorStyleFileSuffix) == 0) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        InteriorStyleParse parsed = readInteriorStyleFile(file);
        const std::string name = file.filename().string();
        if (!parsed.status.ok()) {
            list.refused.emplace_back(name, parsed.status);
            continue;
        }
        if (findInteriorStyle(list, parsed.style.id) != nullptr) {
            list.refused.emplace_back(name, fail(ErrorCode::AlreadyExists,
                                                 "The interior style id \"" + parsed.style.id + "\" is already taken."));
            continue;
        }
        list.styles.push_back({std::move(parsed.style), sample});
    }
}

// The fixture set a template gives in a room, without an id yet. Empty for a single fixture when the room's walls do
// not close, since it then has no middle to go to.
std::optional<FixtureSet> fixtureFromTemplate(const InteriorFixtureTemplate& t, const Floor& floor, const Room& room,
                                              const std::optional<double>& lightLevel)
{
    FixtureSet set;
    set.room = room.id;
    set.kind = t.kind;
    set.layout = t.layout;
    set.spacing = t.spacing;
    if (t.layout == "point") {
        const RoomShape shape = roomShape(floor, room);
        if (!shape.closed) return std::nullopt;
        set.at = PlanXY{shape.labelPoint.x, shape.labelPoint.y};
    }
    if (lightLevel) {
        const FixtureKind* kind = findFixtureKind(t.kind);
        if (kind != nullptr && kind->lights() && kind->defaultPower() > 0.0) set.power = kind->defaultPower() * *lightLevel;
    }
    return set;
}

// The false ceiling as a style gives it: without the asset swapped onto it.
std::optional<FalseCeiling> withoutAsset(std::optional<FalseCeiling> ceiling)
{
    if (ceiling) ceiling->asset.reset();
    return ceiling;
}

// Says whether a value of a room was set by the user by hand: it is set, the style that set the room before is known
// (or there was none) and it differs from what that style gave.
template <typename T>
bool setByHand(const std::optional<T>& current, const std::optional<T>& earlierValue, const detail::InteriorOwner& owner)
{
    if (!owner.keepHandSet || owner.earlierUnknown || !current) return false;
    if (owner.earlier == nullptr) return true;
    return current != earlierValue;
}

// Says whether a fixture set of a room was made by the room's earlier style: from one of its templates.
bool styleMadeSet(const FixtureSet& set, const detail::InteriorOwner& owner)
{
    if (!owner.keepHandSet || owner.earlierUnknown) return true;
    if (owner.earlier == nullptr) return false;
    return std::any_of(owner.earlier->fixtures.begin(), owner.earlier->fixtures.end(), [&](const InteriorFixtureTemplate& t) {
        return t.kind == set.kind && t.layout == set.layout && t.spacing == set.spacing;
    });
}

// Puts the room part of a style on one room of a floor: materials, false ceiling, fixture sets, the light on its
// planned lights and the style id. Values the owner says the user set by hand stay and are listed in report.
void styleRoom(Plan& plan, Floor& floor, Room& room, const InteriorStyle& style, const detail::InteriorOwner& owner,
               InteriorApplyReport& report)
{
    const InteriorRoomLook look = interiorRoomLook(style, room.type);
    const std::optional<InteriorRoomLook> earlierLook =
        owner.earlier ? std::optional<InteriorRoomLook>(interiorRoomLook(*owner.earlier, room.type)) : std::nullopt;
    const auto earlierValue = [&](std::optional<std::string> InteriorRoomLook::*field) {
        return earlierLook ? (*earlierLook).*field : std::optional<std::string>();
    };
    const std::tuple<const char*, std::optional<std::string> Room::*, std::optional<std::string> InteriorRoomLook::*> materials[] = {
        {"floor_material", &Room::floorMaterial, &InteriorRoomLook::floorMaterial},
        {"wall_material", &Room::wallMaterial, &InteriorRoomLook::wallMaterial},
        {"ceiling_material", &Room::ceilingMaterial, &InteriorRoomLook::ceilingMaterial}};
    for (const auto& [what, roomField, lookField] : materials) {
        const std::optional<std::string>& wanted = look.*lookField;
        if (!wanted) continue;
        if (setByHand(room.*roomField, earlierValue(lookField), owner)) {
            if (room.*roomField != wanted) report.kept.push_back({room.id, what});
            continue;
        }
        room.*roomField = wanted;
    }

    const std::optional<FalseCeiling> earlierCeiling = owner.earlier ? owner.earlier->falseCeiling : std::nullopt;
    if (setByHand(withoutAsset(room.falseCeiling), earlierCeiling, owner)) {
        if (withoutAsset(room.falseCeiling) != style.falseCeiling) report.kept.push_back({room.id, "false_ceiling"});
    } else {
        std::optional<PartAsset> ceilingAsset = room.falseCeiling ? room.falseCeiling->asset : std::nullopt;
        room.falseCeiling = style.falseCeiling;
        if (room.falseCeiling) room.falseCeiling->asset = std::move(ceilingAsset);
    }

    std::vector<FixtureSet> old;
    std::set<std::string> handKinds;
    for (const FixtureSet& f : floor.fixtures) {
        if (f.room != room.id) continue;
        if (styleMadeSet(f, owner)) {
            old.push_back(f);
        } else {
            handKinds.insert(f.kind);
        }
    }
    if (std::any_of(style.fixtures.begin(), style.fixtures.end(), [&](const InteriorFixtureTemplate& t) { return handKinds.count(t.kind) != 0; })) {
        report.kept.push_back({room.id, "fixtures"});
    }
    std::erase_if(floor.fixtures, [&](const FixtureSet& f) { return f.room == room.id && styleMadeSet(f, owner); });
    for (const InteriorFixtureTemplate& t : style.fixtures) {
        if (handKinds.count(t.kind) != 0) continue;
        std::optional<FixtureSet> set = fixtureFromTemplate(t, floor, room, style.lightLevel);
        if (!set) continue;
        const auto same = std::find_if(old.begin(), old.end(),
                                       [&](const FixtureSet& f) { return f.kind == t.kind && f.asset.has_value(); });
        if (same != old.end()) {
            set->asset = same->asset;
            same->asset.reset();
        }
        set->id = newId(plan, kFixtureSetIdPrefix);
        floor.fixtures.push_back(std::move(*set));
    }

    report.lightsChanged += detail::styleRoomLights(floor, room, look, earlierLook ? &*earlierLook : nullptr, owner, report.kept);
    room.interiorStyle = style.id;
    report.rooms.push_back(room.id);
}

// Says whether a fill is one only interior styles put on.
bool styleOnlyFill(const std::string& fill)
{
    return std::find(std::begin(kStyleOnlyFills), std::end(kStyleOnlyFills), std::string_view(fill)) != std::end(kStyleOnlyFills);
}

// Puts the window fill of a style on every window it fits, or takes the style only fills off when it is empty.
void styleWindows(Plan& plan, const std::string& fill)
{
    const OpeningFill* entry = fill.empty() ? nullptr : findOpeningFill(fill);
    for (Floor& floor : plan.floors) {
        for (Opening& o : floor.openings) {
            if (o.type != OpeningType::Window) continue;
            if (fill.empty()) {
                if (o.fill && styleOnlyFill(*o.fill)) o.fill.reset();
            } else if (entry != nullptr && entry->fits(OpeningType::Window)) {
                o.fill = fill;
            }
        }
    }
}

// Puts the weathering amount of a style on the look: off for 0, otherwise the amount with the other values kept.
void styleWeathering(LookSettings& look, double amount)
{
    if (amount < kMinWeatheringAmount) {
        look.weathering.reset();
        return;
    }
    if (!look.weathering) look.weathering = Weathering{};
    look.weathering->amount = amount;
}

// Puts the ruin amount of a style on the plan: off for 0, otherwise the amount with the other values kept. A new ruin
// keeps roofs, glass and doors, so a shack still stands and its boarded windows stay; rubble lies about.
void styleRuin(Plan& plan, double amount)
{
    if (amount < kMinRuinAmount) {
        plan.ruin.reset();
        return;
    }
    if (!plan.ruin) {
        Ruin ruin;
        ruin.roofs = false;
        ruin.glass = false;
        ruin.rubble = true;
        plan.ruin = ruin;
    }
    plan.ruin->amount = amount;
}


// Checks the light of a style or of one of its room types. where names it in messages.
Status checkLight(const InteriorLight& light, const std::string& where)
{
    if (light.kelvin && !within(*light.kelvin, kMinInteriorKelvin, kMaxInteriorKelvin)) {
        return invalid("The colour temperature of " + where + " must be from 1000 to 12000 kelvin.");
    }
    std::set<std::string> froms;
    for (const InteriorLightSwap& swap : light.swaps) {
        if (!lowerName(swap.from) || !lowerName(swap.to)) {
            return invalid("A light swap of " + where + " must name fixture types as well formed lower case names.");
        }
        if (swap.from == swap.to) return invalid("A light swap of " + where + " turns " + swap.from + " into itself.");
        if (!froms.insert(swap.from).second) return invalid("The light swap from " + swap.from + " of " + where + " is set twice.");
    }
    return {};
}

// Checks a furniture list of a style or of one of its room types.
Status checkFurniture(const std::vector<std::string>& furniture, const std::string& where)
{
    if (furniture.size() > kMaxInteriorFurniture) {
        return invalid("The furniture of " + where + " may name at most " + std::to_string(kMaxInteriorFurniture) + " assets.");
    }
    std::set<std::string> seen;
    for (const std::string& id : furniture) {
        if (!detail::isMaterialName(id)) {
            return invalid("A furniture asset of " + where + " must use letters, digits, \"_\" and \"-\" and have at most 128 characters.");
        }
        if (!seen.insert(id).second) return invalid("The furniture asset " + id + " of " + where + " is named twice.");
    }
    return {};
}

// The light as an object of the file. Empty when it sets nothing.
nlohmann::ordered_json lightJson(const InteriorLight& light)
{
    nlohmann::ordered_json json = nlohmann::ordered_json::object();
    put(json, "kelvin", light.kelvin);
    if (!light.swaps.empty()) {
        std::vector<InteriorLightSwap> swaps = light.swaps;
        std::sort(swaps.begin(), swaps.end(), [](const InteriorLightSwap& a, const InteriorLightSwap& b) { return a.from < b.from; });
        nlohmann::ordered_json object = nlohmann::ordered_json::object();
        for (const InteriorLightSwap& swap : swaps) object[swap.from] = swap.to;
        json["swaps"] = std::move(object);
    }
    return json;
}

// Reads a light object at a place of the file. Empty status message on success.
InteriorStyleParse readLight(const nlohmann::json& json, const std::string& at, InteriorLight& light)
{
    if (!json.is_object()) return refused("The field \"light\" must be an object.", at);
    std::string bad;
    if (!onlyKeys(json, {"kelvin", "swaps"}, bad)) return refused("The field \"" + bad + "\" is not part of the format.", at + "/" + bad);
    if (!readOptional(json, "kelvin", light.kelvin)) return refused("\"kelvin\" must be a number.", at + "/kelvin");
    if (auto swaps = json.find("swaps"); swaps != json.end()) {
        if (!swaps->is_object()) return refused("\"swaps\" must be an object of fixture types.", at + "/swaps");
        for (auto it = swaps->begin(); it != swaps->end(); ++it) {
            if (!it->is_string()) return refused("A light swap must name a fixture type.", at + "/swaps/" + it.key());
            light.swaps.push_back({it.key(), it->get<std::string>()});
        }
    }
    return {};
}

// Reads a furniture list at a place of the file.
InteriorStyleParse readFurniture(const nlohmann::json& json, const std::string& at, std::vector<std::string>& furniture)
{
    if (!json.is_array()) return refused("The field \"furniture\" must be a list of asset ids.", at);
    for (std::size_t i = 0; i < json.size(); ++i) {
        if (!json[i].is_string()) return refused("A furniture entry must be an asset id.", at + "/" + std::to_string(i));
        furniture.push_back(json[i].get<std::string>());
    }
    return {};
}

// Reads the materials object of the file into three fields.
InteriorStyleParse readMaterials(const nlohmann::json& json, const std::string& at, std::optional<std::string>& floor,
                                 std::optional<std::string>& wall, std::optional<std::string>& ceiling)
{
    if (!json.is_object()) return refused("The field \"materials\" must be an object.", at);
    std::string bad;
    if (!onlyKeys(json, {"floor", "wall", "ceiling"}, bad)) return refused("The surface \"" + bad + "\" is unknown.", at + "/" + bad);
    if (!readOptional(json, "floor", floor)) return refused("The material must be text.", at + "/floor");
    if (!readOptional(json, "wall", wall)) return refused("The material must be text.", at + "/wall");
    if (!readOptional(json, "ceiling", ceiling)) return refused("The material must be text.", at + "/ceiling");
    return {};
}

// The materials object of the file. Empty when no material is set.
nlohmann::ordered_json materialsJson(const std::optional<std::string>& floor, const std::optional<std::string>& wall,
                                     const std::optional<std::string>& ceiling)
{
    nlohmann::ordered_json materials = nlohmann::ordered_json::object();
    put(materials, "floor", floor);
    put(materials, "wall", wall);
    put(materials, "ceiling", ceiling);
    return materials;
}

// Reads one room type entry of "rooms".
InteriorStyleParse readRoomStyle(const nlohmann::json& json, const std::string& at, InteriorRoomStyle& room)
{
    if (!json.is_object()) return refused("A room type entry must be an object.", at);
    std::string bad;
    if (!onlyKeys(json, {"materials", "details", "light", "furniture"}, bad)) {
        return refused("The field \"" + bad + "\" is not part of the format.", at + "/" + bad);
    }
    if (auto it = json.find("materials"); it != json.end()) {
        if (InteriorStyleParse r = readMaterials(*it, at + "/materials", room.floorMaterial, room.wallMaterial, room.ceilingMaterial);
            !r.status.ok()) {
            return r;
        }
    }
    if (auto it = json.find("details"); it != json.end()) {
        const std::string place = at + "/details";
        if (!it->is_object()) return refused("The field \"details\" must be an object.", place);
        if (!onlyKeys(*it, {"skirting", "cornice"}, bad)) return refused("The detail \"" + bad + "\" is unknown.", place + "/" + bad);
        if (!readOptional(*it, "skirting", room.details.skirting)) return refused("\"skirting\" must be true or false.", place + "/skirting");
        if (!readOptional(*it, "cornice", room.details.cornice)) return refused("\"cornice\" must be true or false.", place + "/cornice");
    }
    if (auto it = json.find("light"); it != json.end()) {
        if (InteriorStyleParse r = readLight(*it, at + "/light", room.light); !r.status.ok()) return r;
    }
    if (auto it = json.find("furniture"); it != json.end()) {
        if (InteriorStyleParse r = readFurniture(*it, at + "/furniture", room.furniture); !r.status.ok()) return r;
    }
    return {};
}

// The look of a room type entry put over a base look.
void lookOver(InteriorRoomLook& look, const InteriorRoomStyle& room)
{
    if (room.floorMaterial) look.floorMaterial = room.floorMaterial;
    if (room.wallMaterial) look.wallMaterial = room.wallMaterial;
    if (room.ceilingMaterial) look.ceilingMaterial = room.ceilingMaterial;
    look.details = room.details;
    if (room.light.kelvin) look.light.kelvin = room.light.kelvin;
    for (const InteriorLightSwap& swap : room.light.swaps) {
        auto same = std::find_if(look.light.swaps.begin(), look.light.swaps.end(), [&](const InteriorLightSwap& s) { return s.from == swap.from; });
        if (same != look.light.swaps.end()) {
            *same = swap;
        } else {
            look.light.swaps.push_back(swap);
        }
    }
    if (!room.furniture.empty()) look.furniture = room.furniture;
}

// The owner of a room's values: the earlier style it names, looked up among the given styles and the style itself.
detail::InteriorOwner ownerOf(const std::optional<std::string>& earlierId, const InteriorStyle& style,
                              const InteriorApplyOptions& options)
{
    detail::InteriorOwner owner;
    owner.keepHandSet = options.keepHandSet;
    if (!earlierId) return owner;
    if (*earlierId == style.id) {
        owner.earlier = &style;
        return owner;
    }
    for (const InteriorStyle& s : options.earlier) {
        if (s.id == *earlierId) {
            owner.earlier = &s;
            return owner;
        }
    }
    owner.earlierUnknown = true;
    return owner;
}

}

// Checks a style's own values.
Status checkInteriorStyle(const InteriorStyle& style)
{
    if (!lowerName(style.id)) {
        return invalid("The interior style id must use lower case letters, digits and \"_\", start with a letter and have at most 64 characters.");
    }
    const std::size_t nameLength = characters(style.name);
    if (nameLength == 0 || nameLength > kMaxNameLength) {
        return invalid("The interior style name must be 1 to " + std::to_string(kMaxNameLength) + " characters.");
    }
    if (characters(style.description) > kMaxDescriptionLength) {
        return invalid("The interior style description may have at most " + std::to_string(kMaxDescriptionLength) + " characters.");
    }
    const std::pair<const char*, const std::optional<std::string>*> materials[] = {
        {"floor", &style.floorMaterial}, {"wall", &style.wallMaterial}, {"ceiling", &style.ceilingMaterial}};
    for (const auto& [surface, material] : materials) {
        if (*material && !detail::isMaterialName(**material)) {
            return invalid(std::string("The ") + surface + " material must use letters, digits, \"_\" and \"-\" and have at most 128 characters.");
        }
    }
    if (style.falseCeiling) {
        if (const Status s = checkStyleCeiling(*style.falseCeiling); !s.ok()) return s;
    }
    for (const InteriorFixtureTemplate& t : style.fixtures) {
        if (!lowerName(t.kind)) return invalid("A fixture kind must be a well formed lower case name.");
        if (!knownLayout(t.layout)) return invalid("A fixture layout must be grid, edge, count or point.");
        if (!std::isfinite(t.spacing) || t.spacing <= 0.0) return invalid("A fixture spacing must be above 0 metres.");
    }
    std::set<TrimKind> seenKinds;
    for (const StyleTrimEntry& e : style.trim) {
        if (!seenKinds.insert(e.kind).second) return invalid("The trim kind " + std::string(trimKindName(e.kind)) + " is set twice.");
    }
    if (const Status s = checkTrimSettings(trimWith(TrimSettings{}, style.trim)); !s.ok()) return s;
    if (style.lightLevel && !within(*style.lightLevel, 0.0, kMaxLightLevel)) return invalid("The light level must be from 0 to 4.");
    if (style.weathering && !(*style.weathering == 0.0 || within(*style.weathering, kMinWeatheringAmount, kMaxWeatheringAmount))) {
        return invalid("The weathering must be 0 or from 0.05 to 1.");
    }
    if (style.ruin && !(*style.ruin == 0.0 || within(*style.ruin, kMinRuinAmount, kMaxRuinAmount))) {
        return invalid("The ruin amount must be 0 or from 0.05 to 1.");
    }
    if (style.windowFill && !style.windowFill->empty() && !lowerName(*style.windowFill)) {
        return invalid("The window fill must be a well formed lower case name.");
    }
    if (const Status s = checkLight(style.light, "the style"); !s.ok()) return s;
    if (const Status s = checkFurniture(style.furniture, "the style"); !s.ok()) return s;
    std::set<std::string> roomTypes;
    for (const InteriorRoomStyle& r : style.rooms) {
        if (!lowerName(r.roomType)) return invalid("A room type of the style must be a well formed lower case name.");
        if (!roomTypes.insert(r.roomType).second) return invalid("The room type " + r.roomType + " is set twice.");
        const std::string where = "the room type " + r.roomType;
        for (const std::optional<std::string>* material : {&r.floorMaterial, &r.wallMaterial, &r.ceilingMaterial}) {
            if (*material && !detail::isMaterialName(**material)) {
                return invalid("A material of " + where + " must use letters, digits, \"_\" and \"-\" and have at most 128 characters.");
            }
        }
        if (const Status s = checkLight(r.light, where); !s.ok()) return s;
        if (const Status s = checkFurniture(r.furniture, where); !s.ok()) return s;
    }
    return {};
}

// The style's values with the entry of a room type over them.
InteriorRoomLook interiorRoomLook(const InteriorStyle& style, const std::optional<std::string>& roomType)
{
    InteriorRoomLook look;
    look.floorMaterial = style.floorMaterial;
    look.wallMaterial = style.wallMaterial;
    look.ceilingMaterial = style.ceilingMaterial;
    look.light = style.light;
    look.furniture = style.furniture;
    if (!roomType) return look;
    for (const InteriorRoomStyle& r : style.rooms) {
        if (r.roomType == *roomType) lookOver(look, r);
    }
    return look;
}

// The style's file name.
std::string interiorStyleFileName(std::string_view id)
{
    return std::string(id) + std::string(kInteriorStyleFileSuffix);
}

// Writes a style as the text of its file.
std::string interiorStyleToJson(const InteriorStyle& style)
{
    nlohmann::ordered_json json = nlohmann::ordered_json::object();
    json["format"] = std::string(kInteriorStyleFormatName);
    json["version"] = kInteriorStyleFormatVersion;
    json["id"] = style.id;
    json["name"] = style.name;
    json["description"] = style.description;
    if (style.floorMaterial || style.wallMaterial || style.ceilingMaterial) {
        json["materials"] = materialsJson(style.floorMaterial, style.wallMaterial, style.ceilingMaterial);
    }
    if (style.falseCeiling) {
        const FalseCeiling& c = *style.falseCeiling;
        nlohmann::ordered_json ceiling = nlohmann::ordered_json::object();
        ceiling["style"] = c.style;
        ceiling["drop"] = c.drop;
        ceiling["border"] = c.border;
        ceiling["step"] = c.step;
        ceiling["cove_light"] = c.coveLight;
        ceiling["coffer_size"] = c.cofferSize;
        put(ceiling, "material", c.material);
        json["false_ceiling"] = std::move(ceiling);
    }
    if (!style.fixtures.empty()) {
        nlohmann::ordered_json fixtures = nlohmann::ordered_json::array();
        for (const InteriorFixtureTemplate& t : style.fixtures) {
            nlohmann::ordered_json entry = nlohmann::ordered_json::object();
            entry["kind"] = t.kind;
            entry["layout"] = t.layout;
            entry["spacing"] = t.spacing;
            fixtures.push_back(std::move(entry));
        }
        json["fixtures"] = std::move(fixtures);
    }
    if (!style.trim.empty()) {
        nlohmann::ordered_json trim = nlohmann::ordered_json::object();
        for (const TrimKind kind : kTrimKinds) {
            for (const StyleTrimEntry& e : style.trim) {
                if (e.kind != kind) continue;
                nlohmann::ordered_json entry = nlohmann::ordered_json::object();
                put(entry, "enabled", e.trim.enabled);
                put(entry, "profile", e.trim.profile);
                put(entry, "height", e.trim.height);
                put(entry, "depth", e.trim.depth);
                trim[std::string(trimKindName(kind))] = std::move(entry);
            }
        }
        json["trim"] = std::move(trim);
    }
    put(json, "light_level", style.lightLevel);
    put(json, "weathering", style.weathering);
    put(json, "ruin", style.ruin);
    if (style.windowFill) {
        json["window_fill"] = style.windowFill->empty() ? nlohmann::ordered_json(nullptr) : nlohmann::ordered_json(*style.windowFill);
    }
    if (nlohmann::ordered_json light = lightJson(style.light); !light.empty()) json["light"] = std::move(light);
    if (!style.furniture.empty()) json["furniture"] = style.furniture;
    if (!style.rooms.empty()) {
        std::vector<InteriorRoomStyle> rooms = style.rooms;
        std::sort(rooms.begin(), rooms.end(), [](const InteriorRoomStyle& a, const InteriorRoomStyle& b) { return a.roomType < b.roomType; });
        nlohmann::ordered_json object = nlohmann::ordered_json::object();
        for (const InteriorRoomStyle& r : rooms) {
            nlohmann::ordered_json entry = nlohmann::ordered_json::object();
            if (r.floorMaterial || r.wallMaterial || r.ceilingMaterial) {
                entry["materials"] = materialsJson(r.floorMaterial, r.wallMaterial, r.ceilingMaterial);
            }
            if (r.details.skirting || r.details.cornice) {
                nlohmann::ordered_json details = nlohmann::ordered_json::object();
                put(details, "skirting", r.details.skirting);
                put(details, "cornice", r.details.cornice);
                entry["details"] = std::move(details);
            }
            if (nlohmann::ordered_json light = lightJson(r.light); !light.empty()) entry["light"] = std::move(light);
            if (!r.furniture.empty()) entry["furniture"] = r.furniture;
            object[r.roomType] = std::move(entry);
        }
        json["rooms"] = std::move(object);
    }
    return json.dump(2) + "\n";
}

// Reads the text of a style file.
InteriorStyleParse parseInteriorStyle(std::string_view text)
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded()) return refused("The interior style file is not valid JSON.");
    if (!json.is_object()) return refused("The interior style file must hold one JSON object.");
    std::string bad;
    auto format = json.find("format");
    if (format == json.end() || !format->is_string() || format->get<std::string>() != kInteriorStyleFormatName) {
        return refused("This is not a " + std::string(kInteriorStyleFormatName) + " file.", "/format");
    }
    auto version = json.find("version");
    if (version == json.end() || !version->is_number_integer() || version->get<long long>() < kOldestInteriorStyleFormatVersion ||
        version->get<long long>() > kInteriorStyleFormatVersion) {
        return refused("The interior style file version must be " + std::to_string(kOldestInteriorStyleFormatVersion) + " to " +
                           std::to_string(kInteriorStyleFormatVersion) + ".",
                       "/version");
    }
    const bool version2 = version->get<long long>() >= 2;
    const bool known = version2 ? onlyKeys(json, {"format", "version", "id", "name", "description", "materials", "false_ceiling",
                                                  "fixtures", "trim", "light_level", "weathering", "ruin", "window_fill",
                                                  "dressing_tags", "light", "furniture", "rooms"},
                                           bad)
                                : onlyKeys(json, {"format", "version", "id", "name", "description", "materials", "false_ceiling",
                                                  "fixtures", "trim", "light_level", "weathering", "ruin", "window_fill",
                                                  "dressing_tags"},
                                           bad);
    if (!known) return refused("The field \"" + bad + "\" is not part of the format.", "/" + bad);
    InteriorStyleParse out;
    InteriorStyle& style = out.style;
    for (const char* key : {"id", "name"}) {
        auto it = json.find(key);
        if (it == json.end() || !it->is_string()) {
            return refused(std::string("The field \"") + key + "\" is missing or not text.", std::string("/") + key);
        }
    }
    style.id = json.at("id").get<std::string>();
    style.name = json.at("name").get<std::string>();
    if (!readValue(json, "description", style.description)) return refused("The field \"description\" is not text.", "/description");

    if (auto it = json.find("materials"); it != json.end()) {
        if (InteriorStyleParse r = readMaterials(*it, "/materials", style.floorMaterial, style.wallMaterial, style.ceilingMaterial);
            !r.status.ok()) {
            return r;
        }
    }
    if (auto it = json.find("false_ceiling"); it != json.end()) {
        const std::string at = "/false_ceiling";
        if (!it->is_object()) return refused("The field \"false_ceiling\" must be an object.", at);
        if (!onlyKeys(*it, {"style", "drop", "border", "step", "cove_light", "coffer_size", "material"}, bad)) {
            return refused("The field \"" + bad + "\" is not part of the format.", at + "/" + bad);
        }
        FalseCeiling c;
        if (!readValue(*it, "style", c.style)) return refused("\"style\" must be text.", at + "/style");
        if (!readValue(*it, "drop", c.drop)) return refused("\"drop\" must be a number.", at + "/drop");
        if (!readValue(*it, "border", c.border)) return refused("\"border\" must be a number.", at + "/border");
        if (!readValue(*it, "step", c.step)) return refused("\"step\" must be a number.", at + "/step");
        if (!readValue(*it, "cove_light", c.coveLight)) return refused("\"cove_light\" must be true or false.", at + "/cove_light");
        if (!readValue(*it, "coffer_size", c.cofferSize)) return refused("\"coffer_size\" must be a number.", at + "/coffer_size");
        if (auto m = it->find("material"); m != it->end() && !m->is_null()) {
            if (!m->is_string()) return refused("\"material\" must be text or null.", at + "/material");
            c.material = m->get<std::string>();
        }
        style.falseCeiling = c;
    }
    if (auto it = json.find("fixtures"); it != json.end()) {
        if (!it->is_array()) return refused("The field \"fixtures\" must be a list.", "/fixtures");
        for (std::size_t i = 0; i < it->size(); ++i) {
            const nlohmann::json& entry = (*it)[i];
            const std::string at = "/fixtures/" + std::to_string(i);
            if (!entry.is_object()) return refused("A fixture entry must be an object.", at);
            if (!onlyKeys(entry, {"kind", "layout", "spacing"}, bad)) {
                return refused("The field \"" + bad + "\" is not part of the format.", at + "/" + bad);
            }
            InteriorFixtureTemplate t;
            auto kind = entry.find("kind");
            if (kind == entry.end() || !kind->is_string()) return refused("The fixture \"kind\" is missing or not text.", at + "/kind");
            t.kind = kind->get<std::string>();
            if (!readValue(entry, "layout", t.layout)) return refused("\"layout\" must be text.", at + "/layout");
            if (!readValue(entry, "spacing", t.spacing)) return refused("\"spacing\" must be a number.", at + "/spacing");
            style.fixtures.push_back(std::move(t));
        }
    }
    if (auto it = json.find("trim"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"trim\" must be an object.", "/trim");
        for (auto e = it->begin(); e != it->end(); ++e) {
            if (!trimKindFromName(e.key())) return refused("The trim kind \"" + e.key() + "\" is unknown.", "/trim/" + e.key());
        }
        for (const TrimKind kind : kTrimKinds) {
            auto entry = it->find(std::string(trimKindName(kind)));
            if (entry == it->end()) continue;
            const std::string at = "/trim/" + std::string(trimKindName(kind));
            if (!entry->is_object()) return refused("A trim entry must be an object.", at);
            if (!onlyKeys(*entry, {"enabled", "profile", "height", "depth"}, bad)) {
                return refused("The field \"" + bad + "\" is not part of the format.", at + "/" + bad);
            }
            StyleTrim trim;
            if (!readOptional(*entry, "enabled", trim.enabled)) return refused("\"enabled\" must be true or false.", at + "/enabled");
            if (!readOptional(*entry, "profile", trim.profile)) return refused("\"profile\" must be text.", at + "/profile");
            if (!readOptional(*entry, "height", trim.height)) return refused("\"height\" must be a number.", at + "/height");
            if (!readOptional(*entry, "depth", trim.depth)) return refused("\"depth\" must be a number.", at + "/depth");
            style.trim.push_back({kind, trim});
        }
    }
    if (!readOptional(json, "light_level", style.lightLevel)) return refused("\"light_level\" must be a number.", "/light_level");
    if (!readOptional(json, "weathering", style.weathering)) return refused("\"weathering\" must be a number.", "/weathering");
    if (!readOptional(json, "ruin", style.ruin)) return refused("\"ruin\" must be a number.", "/ruin");
    if (auto it = json.find("window_fill"); it != json.end()) {
        if (it->is_null()) {
            style.windowFill = std::string();
        } else if (it->is_string() && !it->get<std::string>().empty()) {
            style.windowFill = it->get<std::string>();
        } else {
            return refused("\"window_fill\" must be a fill name or null.", "/window_fill");
        }
    }
    if (auto it = json.find("light"); it != json.end()) {
        if (InteriorStyleParse r = readLight(*it, "/light", style.light); !r.status.ok()) return r;
    }
    if (auto it = json.find("furniture"); it != json.end()) {
        if (InteriorStyleParse r = readFurniture(*it, "/furniture", style.furniture); !r.status.ok()) return r;
    }
    if (auto it = json.find("rooms"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"rooms\" must be an object of room types.", "/rooms");
        for (auto e = it->begin(); e != it->end(); ++e) {
            InteriorRoomStyle room;
            room.roomType = e.key();
            if (InteriorStyleParse r = readRoomStyle(*e, "/rooms/" + e.key(), room); !r.status.ok()) return r;
            style.rooms.push_back(std::move(room));
        }
    }
    // "dressing_tags" served set dressing, removed in 0.6.0; an older file keeps opening and the field is ignored.
    if (const Status s = checkInteriorStyle(style); !s.ok()) return refused(s.message);
    return out;
}

// Reads one style file and checks that its name matches its id.
InteriorStyleParse readInteriorStyleFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        InteriorStyleParse r;
        r.status = fail(ErrorCode::CannotRead, "The interior style file " + file.filename().string() + " could not be opened.");
        return r;
    }
    std::ostringstream text;
    text << in.rdbuf();
    InteriorStyleParse parsed = parseInteriorStyle(text.str());
    if (parsed.status.ok() && interiorStyleFileName(parsed.style.id) != file.filename().string()) {
        return refused("The file name must be " + interiorStyleFileName(parsed.style.id) + " for the interior style " + parsed.style.id + ".");
    }
    return parsed;
}

// Reads the sample styles, then the user's.
InteriorStyleList listInteriorStyles(const fs::path& samplesFolder, const fs::path& userFolder)
{
    InteriorStyleList list;
    readFolderInto(list, samplesFolder, true);
    readFolderInto(list, userFolder, false);
    return list;
}

// Looks a style up by its id.
const InteriorStyle* findInteriorStyle(const InteriorStyleList& list, std::string_view id)
{
    for (const InteriorStyleEntry& entry : list.styles) {
        if (entry.style.id == id) return &entry.style;
    }
    return nullptr;
}

// The interiors folder beside the sample styles.
fs::path sampleInteriorStylesFolder(const fs::path& samplesStylesFolder)
{
    return samplesStylesFolder / "interiors";
}

// The interiors folder in the library's styles folder.
fs::path libraryInteriorStylesFolder(const fs::path& libraryRoot)
{
    return libraryRoot / "styles" / "interiors";
}

// Saves a style file in the user's folder.
Status saveUserInteriorStyle(const fs::path& userFolder, const fs::path& samplesFolder, const InteriorStyle& style, bool overwrite)
{
    if (const Status s = checkInteriorStyle(style); !s.ok()) return s;
    const InteriorStyleList samples = listInteriorStyles(samplesFolder, {});
    if (findInteriorStyle(samples, style.id) != nullptr) {
        return fail(ErrorCode::AlreadyExists,
                    "The interior style id " + style.id + " belongs to a style that ships with Plynth. Pick another id.");
    }
    std::error_code ec;
    const fs::path file = userFolder / interiorStyleFileName(style.id);
    if (!overwrite && fs::exists(file, ec)) {
        return fail(ErrorCode::AlreadyExists, "There is already an interior style " + style.id + ". Use --overwrite to replace it.");
    }
    fs::create_directories(userFolder, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The interior styles folder could not be made.");
    return fileio::writeAtomic(file, interiorStyleToJson(style));
}

// Puts the assets tagged with the style id first and keeps the order otherwise.
std::vector<AssetChoice> assetsForStyle(const std::vector<AssetChoice>& choices, std::string_view styleId)
{
    if (styleId.empty()) return choices;
    std::vector<AssetChoice> out = choices;
    std::stable_partition(out.begin(), out.end(), [&](const AssetChoice& choice) {
        return std::find(choice.tags.begin(), choice.tags.end(), styleId) != choice.tags.end();
    });
    return out;
}

// Puts a style on a copy of the project and keeps the copy when it passes every check.
Status applyInteriorStyle(Project& project, const InteriorStyle& style, const InteriorApplyOptions& options,
                          InteriorApplyReport* report)
{
    if (const Status s = checkInteriorStyle(style); !s.ok()) return s;
    Project next = project;
    Plan& plan = next.plan;
    InteriorApplyReport out;
    const bool building = !options.room && !options.floor;
    if (options.floor && findFloor(plan, *options.floor) == nullptr) {
        return fail(ErrorCode::NotFound, "There is no floor " + *options.floor + ".");
    }
    if (building) {
        for (const StyleTrimEntry& e : style.trim) {
            if (e.trim.profile && findTrimProfile(*e.trim.profile) == nullptr) {
                return fail(ErrorCode::NotFound, "There is no trim profile " + *e.trim.profile + ". Run 'plynth trim profiles' to list them.");
            }
        }
    }
    bool roomFound = false;
    for (Floor& floor : plan.floors) {
        if (options.floor && floor.id != *options.floor) continue;
        for (Room& r : floor.rooms) {
            if (options.room && r.id != *options.room) continue;
            roomFound = true;
            styleRoom(plan, floor, r, style, ownerOf(r.interiorStyle, style, options), out);
        }
    }
    if (options.room && !roomFound) {
        return fail(ErrorCode::NotFound, options.floor ? "There is no room " + *options.room + " on floor " + *options.floor + "."
                                                       : "There is no room " + *options.room + ".");
    }
    if (building) {
        next.settings.trim = trimWith(next.settings.trim, style.trim);
        if (const Status s = checkTrimSettings(next.settings.trim); !s.ok()) return s;
        if (style.weathering) styleWeathering(next.settings.look, *style.weathering);
        if (const Status s = checkLookSettings(next.settings.look, ""); !s.ok()) return s;
        if (style.ruin) styleRuin(plan, *style.ruin);
        if (plan.ruin) {
            if (const Status s = checkRuin(*plan.ruin, ""); !s.ok()) return s;
        }
        if (style.windowFill) styleWindows(plan, *style.windowFill);
        detail::styleRoomTypeDetails(plan, style, ownerOf(plan.interiorStyle, style, options), out.kept);
        plan.interiorStyle = style.id;
    }
    if (const Status s = checkPlan(plan); !s.ok()) return s;

    if (options.furnish) {
        for (const Id& roomId : out.rooms) {
            const Floor* floor = findFloorContaining(plan, roomId);
            const Room* room = floor == nullptr ? nullptr : findRoom(*floor, roomId);
            if (room == nullptr || !room->type) continue;
            const bool hasItems = std::any_of(floor->items.begin(), floor->items.end(), [&](const Item& i) { return i.room == roomId; });
            const FurnishPreset* preset = furnishPresetForRoomType(*room->type);
            if (hasItems || preset == nullptr) continue;
            const FurnishPlan planned = planFurnishing(*floor, *room, *preset, options.assets, 0,
                                                       furnishPreferenceFor(interiorRoomLook(style, room->type), options.plynthItems));
            if (!planned.status.ok() || planned.items.empty()) continue;
            const Id floorId = floor->id;
            for (const FurnishedItem& made : planned.items) {
                PlaceItemCommand place(floorId, made.item);
                if (const Status s = place.apply(next); !s.ok()) return s;
                ++out.itemsPlaced;
            }
            out.furnished.push_back(roomId);
        }
    }
    project = std::move(next);
    if (report != nullptr) *report = std::move(out);
    return {};
}

// The style on one room, or on every room and the building, keeping values set by hand.
Status applyInteriorStyle(Project& project, const InteriorStyle& style, const std::optional<Id>& room)
{
    InteriorApplyOptions options;
    options.room = room;
    return applyInteriorStyle(project, style, options);
}

// The look's furniture first, then Plynth's own items after the assets tagged with the style.
FurnishPreference furnishPreferenceFor(const InteriorRoomLook& look, const std::vector<std::string>& plynthItems)
{
    FurnishPreference preference;
    preference.first = look.furniture;
    preference.fallback = plynthItems;
    return preference;
}

// Reads the sample asset ids from samples.json in the folder that holds the sample styles.
std::vector<std::string> plynthItemIds()
{
    const fs::path styles = sampleStylesFolder();
    if (styles.empty()) return {};
    const SamplesRead read = readSamples(styles.parent_path());
    std::vector<std::string> ids;
    if (!read.status.ok()) return ids;
    for (const SampleAsset& asset : read.index.assets) ids.push_back(asset.id);
    return ids;
}

// Makes a style from what a room, or the first furnished room and the building, use now.
InteriorStyle interiorStyleFromProject(const Project& project, const std::optional<Id>& room, std::string id,
                                       std::string name, std::string description)
{
    InteriorStyle style;
    style.id = std::move(id);
    style.name = std::move(name);
    style.description = std::move(description);
    const Plan& plan = project.plan;
    const Floor* sourceFloor = nullptr;
    const Room* source = nullptr;
    for (const Floor& floor : plan.floors) {
        for (const Room& r : floor.rooms) {
            if (source != nullptr) break;
            const bool hasSets = std::any_of(floor.fixtures.begin(), floor.fixtures.end(), [&](const FixtureSet& f) { return f.room == r.id; });
            const bool wanted = room ? r.id == *room
                                     : (r.floorMaterial || r.wallMaterial || r.ceilingMaterial || r.falseCeiling || hasSets);
            if (wanted) {
                sourceFloor = &floor;
                source = &r;
            }
        }
    }
    if (source != nullptr) {
        style.floorMaterial = source->floorMaterial;
        style.wallMaterial = source->wallMaterial;
        style.ceilingMaterial = source->ceilingMaterial;
        if (source->falseCeiling) {
            style.falseCeiling = *source->falseCeiling;
            style.falseCeiling->asset.reset();
        }
        for (const FixtureSet& f : sourceFloor->fixtures) {
            if (f.room == source->id) style.fixtures.push_back({f.kind, f.layout, f.spacing});
        }
    }
    if (room) return style;

    for (const TrimKind kind : kTrimKinds) {
        const TrimStyle& s = trimStyle(project.settings.trim, kind);
        style.trim.push_back({kind, StyleTrim{s.enabled, s.profile, s.height, s.depth}});
    }
    style.weathering = project.settings.look.weathering ? project.settings.look.weathering->amount : 0.0;
    style.ruin = plan.ruin ? plan.ruin->amount : 0.0;
    std::optional<std::string> shared;
    bool same = true;
    for (const Floor& floor : plan.floors) {
        for (const Opening& o : floor.openings) {
            if (o.type != OpeningType::Window) continue;
            const std::string fill = o.fill.value_or(std::string());
            if (!shared) {
                shared = fill;
            } else if (*shared != fill) {
                same = false;
            }
        }
    }
    if (same && shared && !shared->empty()) style.windowFill = shared;
    return style;
}

// Reads the styles in the samples folder.
InteriorStyleList sampleInteriorStyles()
{
    const fs::path styles = sampleStylesFolder();
    if (styles.empty()) return {};
    return listInteriorStyles(sampleInteriorStylesFolder(styles), {});
}

}
