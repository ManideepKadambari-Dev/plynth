#include "plynth/core/InteriorStyles.h"

#include "FileIo.h"
#include "commands/CommandSupport.h"
#include "plynth/core/CeilingFixtures.h"
#include "plynth/core/Facade.h"
#include "plynth/core/Library.h"
#include "plynth/core/LookSettings.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/Ruins.h"
#include "plynth/core/TrimProfiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <set>
#include <sstream>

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

// Puts the room part of a style on one room of a floor: materials, false ceiling, fixture sets and the style id.
void styleRoom(Plan& plan, Floor& floor, Room& room, const InteriorStyle& style)
{
    if (style.floorMaterial) room.floorMaterial = style.floorMaterial;
    if (style.wallMaterial) room.wallMaterial = style.wallMaterial;
    if (style.ceilingMaterial) room.ceilingMaterial = style.ceilingMaterial;

    std::optional<PartAsset> ceilingAsset = room.falseCeiling ? room.falseCeiling->asset : std::nullopt;
    room.falseCeiling = style.falseCeiling;
    if (room.falseCeiling) room.falseCeiling->asset = std::move(ceilingAsset);

    std::vector<FixtureSet> old;
    for (const FixtureSet& f : floor.fixtures) {
        if (f.room == room.id) old.push_back(f);
    }
    std::erase_if(floor.fixtures, [&](const FixtureSet& f) { return f.room == room.id; });
    for (const InteriorFixtureTemplate& t : style.fixtures) {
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
    room.interiorStyle = style.id;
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
    for (const std::string& tag : style.dressingTags) {
        const std::size_t n = characters(tag);
        if (n == 0 || n > 64) return invalid("A dressing tag must be 1 to 64 characters.");
    }
    return {};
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
        nlohmann::ordered_json materials = nlohmann::ordered_json::object();
        put(materials, "floor", style.floorMaterial);
        put(materials, "wall", style.wallMaterial);
        put(materials, "ceiling", style.ceilingMaterial);
        json["materials"] = std::move(materials);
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
    if (!style.dressingTags.empty()) json["dressing_tags"] = style.dressingTags;
    return json.dump(2) + "\n";
}

// Reads the text of a style file.
InteriorStyleParse parseInteriorStyle(std::string_view text)
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded()) return refused("The interior style file is not valid JSON.");
    if (!json.is_object()) return refused("The interior style file must hold one JSON object.");
    std::string bad;
    if (!onlyKeys(json, {"format", "version", "id", "name", "description", "materials", "false_ceiling", "fixtures", "trim",
                         "light_level", "weathering", "ruin", "window_fill", "dressing_tags"},
                  bad)) {
        return refused("The field \"" + bad + "\" is not part of the format.", "/" + bad);
    }
    auto format = json.find("format");
    if (format == json.end() || !format->is_string() || format->get<std::string>() != kInteriorStyleFormatName) {
        return refused("This is not a " + std::string(kInteriorStyleFormatName) + " file.", "/format");
    }
    auto version = json.find("version");
    if (version == json.end() || !version->is_number_integer() || version->get<long long>() != kInteriorStyleFormatVersion) {
        return refused("The interior style file version must be " + std::to_string(kInteriorStyleFormatVersion) + ".", "/version");
    }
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
        if (!it->is_object()) return refused("The field \"materials\" must be an object.", "/materials");
        if (!onlyKeys(*it, {"floor", "wall", "ceiling"}, bad)) return refused("The surface \"" + bad + "\" is unknown.", "/materials/" + bad);
        if (!readOptional(*it, "floor", style.floorMaterial)) return refused("The material must be text.", "/materials/floor");
        if (!readOptional(*it, "wall", style.wallMaterial)) return refused("The material must be text.", "/materials/wall");
        if (!readOptional(*it, "ceiling", style.ceilingMaterial)) return refused("The material must be text.", "/materials/ceiling");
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
    if (auto it = json.find("dressing_tags"); it != json.end()) {
        if (!it->is_array()) return refused("The field \"dressing_tags\" must be a list.", "/dressing_tags");
        for (std::size_t i = 0; i < it->size(); ++i) {
            if (!(*it)[i].is_string()) return refused("A dressing tag must be text.", "/dressing_tags/" + std::to_string(i));
            style.dressingTags.push_back((*it)[i].get<std::string>());
        }
    }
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
Status applyInteriorStyle(Project& project, const InteriorStyle& style, const std::optional<Id>& room)
{
    if (const Status s = checkInteriorStyle(style); !s.ok()) return s;
    Project next = project;
    Plan& plan = next.plan;
    if (room) {
        Floor* home = nullptr;
        Room* target = nullptr;
        for (Floor& floor : plan.floors) {
            if (Room* found = findRoom(floor, *room)) {
                home = &floor;
                target = found;
                break;
            }
        }
        if (target == nullptr) return fail(ErrorCode::NotFound, "There is no room " + *room + ".");
        styleRoom(plan, *home, *target, style);
    } else {
        for (const StyleTrimEntry& e : style.trim) {
            if (e.trim.profile && findTrimProfile(*e.trim.profile) == nullptr) {
                return fail(ErrorCode::NotFound, "There is no trim profile " + *e.trim.profile + ". Run 'plynth trim profiles' to list them.");
            }
        }
        for (Floor& floor : plan.floors) {
            for (Room& r : floor.rooms) styleRoom(plan, floor, r, style);
        }
        next.settings.trim = trimWith(next.settings.trim, style.trim);
        if (const Status s = checkTrimSettings(next.settings.trim); !s.ok()) return s;
        if (style.weathering) styleWeathering(next.settings.look, *style.weathering);
        if (const Status s = checkLookSettings(next.settings.look, ""); !s.ok()) return s;
        if (style.ruin) styleRuin(plan, *style.ruin);
        if (plan.ruin) {
            if (const Status s = checkRuin(*plan.ruin, ""); !s.ok()) return s;
        }
        if (style.windowFill) styleWindows(plan, *style.windowFill);
        plan.interiorStyle = style.id;
    }
    if (const Status s = checkPlan(plan); !s.ok()) return s;
    project = std::move(next);
    return {};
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
