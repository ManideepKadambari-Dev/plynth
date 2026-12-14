#include "plynth/core/Styles.h"

#include "FileIo.h"
#include "commands/CommandSupport.h"
#include "plynth/core/ArchDetails.h"
#include "plynth/core/Decals.h"
#include "plynth/core/ExportGroups.h"
#include "plynth/core/PlanShapes.h"
#include "plynth/core/Railings.h"
#include "plynth/core/Roofs.h"
#include "plynth/core/TrimProfiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

constexpr TrimKind kTrimKinds[] = {TrimKind::Skirting, TrimKind::Cornice, TrimKind::Casing, TrimKind::Sill,
                                   TrimKind::Railing};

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

// Position of a surface in the list of all surfaces, for sorting.
std::size_t surfaceIndex(Surface surface)
{
    const auto all = allSurfaces();
    return static_cast<std::size_t>(std::find(all.begin(), all.end(), surface) - all.begin());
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

// Puts a style's roof on one set of roof settings.
void applyRoof(RoofSettings& settings, const StyleRoof& roof)
{
    settings.type = roof.type;
    if (roof.pitch) settings.pitch = *roof.pitch;
    if (roof.overhang) settings.overhang = *roof.overhang;
    if (roof.parapet) settings.parapet = *roof.parapet;
}

// Clears the materials the objects of the plan name for the surfaces the style sets.
void clearOverrides(Plan& plan, const std::set<Surface>& surfaces)
{
    const auto sets = [&](Surface s) { return surfaces.count(s) > 0; };
    for (Floor& floor : plan.floors) {
        if (sets(Surface::WallInside)) {
            for (Wall& w : floor.walls) w.materialInside.reset();
            for (Room& r : floor.rooms) r.wallMaterial.reset();
        }
        if (sets(Surface::WallOutside)) {
            for (Wall& w : floor.walls) w.materialOutside.reset();
        }
        if (sets(Surface::Floor)) {
            for (Room& r : floor.rooms) r.floorMaterial.reset();
        }
        if (sets(Surface::Ceiling)) {
            for (Room& r : floor.rooms) r.ceilingMaterial.reset();
        }
        if (sets(Surface::Stair)) {
            for (Stair& s : floor.stairs) s.material.reset();
        }
        if (sets(Surface::Deck)) {
            for (Deck& d : floor.decks) {
                d.material.reset();
                d.skirtMaterial.reset();
            }
        }
        for (Railing& r : floor.railings) {
            if (sets(Surface::Railing)) r.material.reset();
            if (sets(Surface::Glass)) r.glassMaterial.reset();
        }
    }
    if (sets(Surface::Roof) || sets(Surface::FlatRoof)) {
        for (RoofSection& s : plan.roofSections) s.material.reset();
    }
}

// A refused style file.
StyleParse refused(std::string message, std::string where = {})
{
    StyleParse r;
    r.status = fail(ErrorCode::BadFile, std::move(message), std::move(where));
    return r;
}

// Says whether every key of an object is in the list.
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

// Reads an optional number, bool or text field. False when it is there with the wrong type.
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

// Says whether a number is a fraction from 0 to 1.
bool unitNumber(const std::optional<double>& v)
{
    return !v || (std::isfinite(*v) && *v >= 0.0 && *v <= 1.0);
}

// The weathering of a style as the object of its file.
nlohmann::ordered_json weatheringToJson(const Weathering& w)
{
    nlohmann::ordered_json out = nlohmann::ordered_json::object();
    out["amount"] = w.amount;
    out["dirt_height"] = w.dirtHeight;
    out["streaks"] = w.streaks;
    out["edge_wear"] = w.edgeWear;
    out["seed"] = w.seed;
    return out;
}

// Writes the fields of an optional into an object when set.
template <typename T>
void put(nlohmann::ordered_json& object, const char* key, const std::optional<T>& value)
{
    if (value) object[key] = *value;
}

}

// Checks the values of a style.
Status checkStyle(const Style& style)
{
    if (!lowerName(style.id)) {
        return fail(ErrorCode::InvalidValue,
                    "The style id must use lower case letters, digits and \"_\", start with a letter and have at most 64 characters.");
    }
    const std::size_t nameLength = characters(style.name);
    if (nameLength == 0 || nameLength > kMaxStyleNameLength) {
        return fail(ErrorCode::InvalidValue, "The style name must be 1 to " + std::to_string(kMaxStyleNameLength) + " characters.");
    }
    if (characters(style.description) > kMaxStyleDescriptionLength) {
        return fail(ErrorCode::InvalidValue,
                    "The style description may have at most " + std::to_string(kMaxStyleDescriptionLength) + " characters.");
    }
    std::set<Surface> seenSurfaces;
    for (const StyleMaterial& m : style.materials) {
        if (!seenSurfaces.insert(m.surface).second) {
            return fail(ErrorCode::InvalidValue, "The surface " + std::string(surfaceName(m.surface)) + " is set twice.");
        }
        if (!detail::isMaterialName(m.material)) {
            return fail(ErrorCode::InvalidValue, "The material for " + std::string(surfaceName(m.surface)) +
                                                     " must use letters, digits, \"_\" and \"-\" and have at most 128 characters.");
        }
    }
    std::set<TrimKind> seenKinds;
    for (const StyleTrimEntry& e : style.trim) {
        if (!seenKinds.insert(e.kind).second) {
            return fail(ErrorCode::InvalidValue, "The trim kind " + std::string(trimKindName(e.kind)) + " is set twice.");
        }
    }
    if (const Status s = checkTrimSettings(trimWith(TrimSettings{}, style.trim)); !s.ok()) return s;
    if (style.roof) {
        const StyleRoof& r = *style.roof;
        if (!lowerName(r.type)) return fail(ErrorCode::InvalidValue, "The roof type must be a well formed lower case name.");
        const auto inRange = [](const std::optional<double>& v, double max) {
            return !v || (std::isfinite(*v) && *v >= 0.0 && *v <= max);
        };
        if (!inRange(r.pitch, kMaxRoofPitch)) {
            return fail(ErrorCode::InvalidValue, "The roof pitch must be from 0 to " + std::to_string(static_cast<int>(kMaxRoofPitch)) + " degrees.");
        }
        if (!inRange(r.overhang, kMaxRoofOverhang)) {
            return fail(ErrorCode::InvalidValue, "The roof overhang must be from 0 to 2 metres.");
        }
        if (!inRange(r.parapet, kMaxParapet)) return fail(ErrorCode::InvalidValue, "The roof parapet must be from 0 to 3 metres.");
    }
    if (style.railingStyle && !lowerName(*style.railingStyle)) {
        return fail(ErrorCode::InvalidValue, "The railing style must be a well formed lower case name.");
    }
    if (style.windows && style.windows->casingProfile && !lowerName(*style.windows->casingProfile)) {
        return fail(ErrorCode::InvalidValue, "The window casing profile must be a well formed lower case name.");
    }
    if (style.weathering && !style.weathering->off) {
        LookSettings look;
        look.weathering = style.weathering->weathering;
        if (const Status s = checkLookSettings(look, {}); !s.ok()) return s;
    }
    if (style.decals) {
        if (style.decals->size() > kMaxStyleDecalRules) {
            return fail(ErrorCode::InvalidValue, "A style may have at most " + std::to_string(kMaxStyleDecalRules) + " decal rules.");
        }
        for (const StyleDecalRule& d : *style.decals) {
            if (!lowerName(d.rule)) return fail(ErrorCode::InvalidValue, "A decal rule must be a well formed lower case name.");
            if (!d.decal.empty() && !detail::isMaterialName(d.decal)) {
                return fail(ErrorCode::InvalidValue, "The decal " + d.decal + " must use letters, digits, \"_\" and \"-\".");
            }
            if (d.seed > static_cast<unsigned>(INT32_MAX)) {
                return fail(ErrorCode::InvalidValue, "A decal rule seed must be from 0 to 2147483647.");
            }
        }
    }
    if (style.variation) {
        const StyleVariation& v = *style.variation;
        if (!unitNumber(v.wear) || !unitNumber(v.dirt) || !unitNumber(v.random)) {
            return fail(ErrorCode::InvalidValue, "The variation wear, dirt and random must be from 0 to 1.");
        }
    }
    const bool windowsSet = style.windows &&
                            (style.windows->frame || style.windows->casing || style.windows->sill || style.windows->casingProfile);
    if (style.materials.empty() && style.trim.empty() && !style.roof && !style.railingStyle && !windowsSet && !style.weathering &&
        !style.decals && !style.variation) {
        return fail(ErrorCode::InvalidValue, "The style sets nothing.");
    }
    return {};
}

// Checks that every registry entry the style names exists.
Status checkStyleReferences(const Style& style)
{
    if (style.roof && findRoofType(style.roof->type) == nullptr) {
        return fail(ErrorCode::NotFound, "There is no roof type " + style.roof->type + ". Run 'plynth roof types' to list them.");
    }
    if (style.railingStyle && findRailingStyle(*style.railingStyle) == nullptr) {
        return fail(ErrorCode::NotFound,
                    "There is no railing style " + *style.railingStyle + ". Run 'plynth railing styles' to list them.");
    }
    for (const StyleTrimEntry& e : style.trim) {
        if (e.trim.profile && findTrimProfile(*e.trim.profile) == nullptr) {
            return fail(ErrorCode::NotFound,
                        "There is no trim profile " + *e.trim.profile + ". Run 'plynth trim profiles' to list them.");
        }
    }
    if (style.windows && style.windows->casingProfile && findTrimProfile(*style.windows->casingProfile) == nullptr) {
        return fail(ErrorCode::NotFound, "There is no trim profile " + *style.windows->casingProfile + ". Run 'plynth trim profiles' to list them.");
    }
    if (style.decals) {
        for (const StyleDecalRule& d : *style.decals) {
            if (findDecalRule(d.rule) == nullptr) {
                return fail(ErrorCode::NotFound, "There is no decal rule " + d.rule + ". Run 'plynth decal rules' to list them.");
            }
        }
    }
    return {};
}

// Puts a style on a copy of the project and keeps the copy when it passes every check.
Status applyStyle(Project& project, const Style& style, const StyleApplyOptions& options)
{
    if (const Status s = checkStyle(style); !s.ok()) return s;
    if (const Status s = checkStyleReferences(style); !s.ok()) return s;

    Project next = project;
    std::set<Surface> surfaces;
    for (const StyleMaterial& m : style.materials) {
        setMaterialDefault(next.settings.materials, m.surface, m.material);
        surfaces.insert(m.surface);
    }
    next.settings.trim = trimWith(next.settings.trim, style.trim);
    if (const Status s = checkTrimSettings(next.settings.trim); !s.ok()) return s;

    Plan& plan = next.plan;
    if (style.roof) {
        applyRoof(plan.roof, *style.roof);
        if (const Status s = checkRoofSettings(plan.roof); !s.ok()) return s;
        for (RoofSection& section : plan.roofSections) {
            applyRoof(section.settings, *style.roof);
            if (const Status s = checkRoofSettings(section.settings); !s.ok()) return s;
        }
    }
    if (style.railingStyle) {
        for (Floor& floor : plan.floors) {
            for (Railing& r : floor.railings) r.style = *style.railingStyle;
        }
        for (SiteBoundary& b : plan.site.boundaries) {
            if (b.kind == BoundaryKind::Fence) b.style = *style.railingStyle;
        }
    }
    if (style.windows) {
        const StyleWindows& w = *style.windows;
        for (Floor& floor : plan.floors) {
            for (Opening& o : floor.openings) {
                if (o.type != OpeningType::Window) continue;
                if (w.frame) o.trim.frame = *w.frame;
                if (w.casing) o.trim.casing = *w.casing;
                if (w.sill) o.trim.sill = *w.sill;
                if (w.casingProfile) o.trim.casingProfile = *w.casingProfile;
            }
        }
    }
    if (style.weathering) {
        if (style.weathering->off) {
            next.settings.look.weathering.reset();
        } else {
            next.settings.look.weathering = style.weathering->weathering;
        }
        if (const Status s = checkLookSettings(next.settings.look, {}); !s.ok()) return s;
    }
    if (style.decals) {
        for (Floor& floor : plan.floors) {
            std::erase_if(floor.decals, [](const Decal& d) { return d.style.has_value(); });
        }
        for (Floor& floor : plan.floors) {
            for (const StyleDecalRule& rule : *style.decals) {
                const DecalRule* placer = findDecalRule(rule.rule);
                const DecalEntry* entry = findDecalEntry(rule.decal.empty() ? placer->defaultDecal() : std::string_view(rule.decal));
                if (entry == nullptr) {
                    return fail(ErrorCode::NotFound, "There is no decal " + rule.decal + " in the decal library.");
                }
                for (Decal decal : placer->place(floor, *entry, rule.seed)) {
                    decal.id = newId(plan, kDecalIdPrefix);
                    decal.style = style.id;
                    if (const Status s = checkDecalValues(decal, {}); !s.ok()) return s;
                    floor.decals.push_back(std::move(decal));
                }
            }
        }
    }
    if (options.clearOverrides) clearOverrides(plan, surfaces);
    if (std::optional<PlanDetails> details = styleDetails(style.id, plan.details)) plan.details = std::move(*details);
    if (const Status s = checkPlan(plan); !s.ok()) return s;
    project = std::move(next);
    return {};
}

// Puts a style's variation on a link's variation.
bool applyStyleVariation(const Style& style, EngineVariation& variation)
{
    if (!style.variation) return false;
    const StyleVariation& v = *style.variation;
    if (!v.wear && !v.dirt && !v.random) return false;
    if (v.wear) variation.wear = *v.wear;
    if (v.dirt) variation.dirt = *v.dirt;
    if (v.random) variation.random = *v.random;
    return true;
}

// Makes a style from the project's current look.
Style styleFromProject(const Project& project, std::string id, std::string name, std::string description)
{
    Style style;
    style.id = std::move(id);
    style.name = std::move(name);
    style.description = std::move(description);
    for (const Surface surface : allSurfaces()) {
        const auto& material = materialDefault(project.settings.materials, surface);
        if (material && !material->empty()) style.materials.push_back({surface, *material});
    }
    for (const TrimKind kind : kTrimKinds) {
        const TrimStyle& s = trimStyle(project.settings.trim, kind);
        StyleTrim t;
        t.enabled = s.enabled;
        t.profile = s.profile;
        t.height = s.height;
        t.depth = s.depth;
        style.trim.push_back({kind, t});
    }
    const RoofSettings& roof = project.plan.roof;
    style.roof = StyleRoof{roof.type, roof.pitch, roof.overhang, roof.parapet};
    for (const Floor& floor : project.plan.floors) {
        if (!floor.railings.empty()) {
            style.railingStyle = floor.railings.front().style;
            break;
        }
    }
    for (const Floor& floor : project.plan.floors) {
        for (const Opening& o : floor.openings) {
            if (o.type != OpeningType::Window) continue;
            if (o.trim.frame || o.trim.casing || o.trim.sill || o.trim.casingProfile) {
                style.windows = StyleWindows{o.trim.frame, o.trim.casing, o.trim.sill, o.trim.casingProfile};
                break;
            }
        }
        if (style.windows) break;
    }
    if (project.settings.look.weathering) style.weathering = StyleWeathering{false, *project.settings.look.weathering};
    return style;
}

// The variation a saved style gets from a link.
std::optional<StyleVariation> styleVariationFrom(const EngineVariation& variation)
{
    if (variation.wear <= 0.0 && variation.dirt <= 0.0 && variation.random <= 0.0) return std::nullopt;
    return StyleVariation{variation.wear, variation.dirt, variation.random};
}

// The file name of a style.
std::string styleFileName(std::string_view id)
{
    return std::string(id) + std::string(kStyleFileSuffix);
}

// Writes a style as the text of its file.
std::string styleToJson(const Style& style)
{
    nlohmann::ordered_json json = nlohmann::ordered_json::object();
    json["format"] = std::string(kStyleFormatName);
    json["version"] = kStyleFormatVersion;
    json["id"] = style.id;
    json["name"] = style.name;
    json["description"] = style.description;
    if (!style.materials.empty()) {
        std::vector<StyleMaterial> sorted = style.materials;
        std::sort(sorted.begin(), sorted.end(),
                  [](const StyleMaterial& a, const StyleMaterial& b) { return surfaceIndex(a.surface) < surfaceIndex(b.surface); });
        nlohmann::ordered_json materials = nlohmann::ordered_json::object();
        for (const StyleMaterial& m : sorted) materials[std::string(surfaceName(m.surface))] = m.material;
        json["materials"] = std::move(materials);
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
    if (style.roof) {
        nlohmann::ordered_json roof = nlohmann::ordered_json::object();
        roof["type"] = style.roof->type;
        put(roof, "pitch", style.roof->pitch);
        put(roof, "overhang", style.roof->overhang);
        put(roof, "parapet", style.roof->parapet);
        json["roof"] = std::move(roof);
    }
    if (style.railingStyle) {
        nlohmann::ordered_json railing = nlohmann::ordered_json::object();
        railing["style"] = *style.railingStyle;
        json["railing"] = std::move(railing);
    }
    if (style.windows) {
        nlohmann::ordered_json windows = nlohmann::ordered_json::object();
        put(windows, "frame", style.windows->frame);
        put(windows, "casing", style.windows->casing);
        put(windows, "sill", style.windows->sill);
        put(windows, "casing_profile", style.windows->casingProfile);
        json["windows"] = std::move(windows);
    }
    if (style.weathering) {
        json["weathering"] = style.weathering->off ? nlohmann::ordered_json(nullptr) : weatheringToJson(style.weathering->weathering);
    }
    if (style.decals) {
        nlohmann::ordered_json decals = nlohmann::ordered_json::array();
        for (const StyleDecalRule& d : *style.decals) {
            nlohmann::ordered_json rule = nlohmann::ordered_json::object();
            rule["rule"] = d.rule;
            if (!d.decal.empty()) rule["decal"] = d.decal;
            rule["seed"] = d.seed;
            decals.push_back(std::move(rule));
        }
        json["decals"] = std::move(decals);
    }
    if (style.variation) {
        nlohmann::ordered_json variation = nlohmann::ordered_json::object();
        put(variation, "wear", style.variation->wear);
        put(variation, "dirt", style.variation->dirt);
        put(variation, "random", style.variation->random);
        json["variation"] = std::move(variation);
    }
    return json.dump(2) + "\n";
}

// Reads the text of a style file.
StyleParse parseStyle(std::string_view text)
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded()) return refused("The style file is not valid JSON.");
    if (!json.is_object()) return refused("The style file must hold one JSON object.");
    std::string bad;
    if (!onlyKeys(json, {"format", "version", "id", "name", "description", "materials", "trim", "roof", "railing", "windows",
                         "weathering", "decals", "variation"}, bad)) {
        return refused("The field \"" + bad + "\" is not part of the format.", "/" + bad);
    }
    auto format = json.find("format");
    if (format == json.end() || !format->is_string() || format->get<std::string>() != kStyleFormatName) {
        return refused("This is not a " + std::string(kStyleFormatName) + " file.", "/format");
    }
    auto version = json.find("version");
    if (version == json.end() || !version->is_number_integer() ||
        (version->get<long long>() != kStyleFormatVersion && version->get<long long>() != 1)) {
        return refused("The style file version must be 1 or " + std::to_string(kStyleFormatVersion) + ".", "/version");
    }
    if (version->get<long long>() == 1) {
        for (const char* key : {"weathering", "decals", "variation"}) {
            if (json.contains(key)) return refused(std::string("The field \"") + key + "\" needs version 2.", std::string("/") + key);
        }
    }
    StyleParse out;
    for (const char* key : {"id", "name"}) {
        auto it = json.find(key);
        if (it == json.end() || !it->is_string()) return refused(std::string("The field \"") + key + "\" is missing or not text.", std::string("/") + key);
    }
    out.style.id = json.at("id").get<std::string>();
    out.style.name = json.at("name").get<std::string>();
    if (auto it = json.find("description"); it != json.end()) {
        if (!it->is_string()) return refused("The field \"description\" is not text.", "/description");
        out.style.description = it->get<std::string>();
    }
    if (auto it = json.find("materials"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"materials\" must be an object.", "/materials");
        for (auto m = it->begin(); m != it->end(); ++m) {
            const std::optional<Surface> surface = surfaceFromName(m.key());
            if (!surface) return refused("The surface \"" + m.key() + "\" is unknown.", "/materials/" + m.key());
            if (!m->is_string()) return refused("The material must be text.", "/materials/" + m.key());
            out.style.materials.push_back({*surface, m->get<std::string>()});
        }
        std::sort(out.style.materials.begin(), out.style.materials.end(), [](const StyleMaterial& a, const StyleMaterial& b) {
            return surfaceIndex(a.surface) < surfaceIndex(b.surface);
        });
    }
    if (auto it = json.find("trim"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"trim\" must be an object.", "/trim");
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
            out.style.trim.push_back({kind, trim});
        }
        for (auto e = it->begin(); e != it->end(); ++e) {
            if (!trimKindFromName(e.key())) return refused("The trim kind \"" + e.key() + "\" is unknown.", "/trim/" + e.key());
        }
    }
    if (auto it = json.find("roof"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"roof\" must be an object.", "/roof");
        if (!onlyKeys(*it, {"type", "pitch", "overhang", "parapet"}, bad)) {
            return refused("The field \"" + bad + "\" is not part of the format.", "/roof/" + bad);
        }
        StyleRoof roof;
        auto type = it->find("type");
        if (type == it->end() || !type->is_string()) return refused("The roof \"type\" is missing or not text.", "/roof/type");
        roof.type = type->get<std::string>();
        if (!readOptional(*it, "pitch", roof.pitch)) return refused("\"pitch\" must be a number.", "/roof/pitch");
        if (!readOptional(*it, "overhang", roof.overhang)) return refused("\"overhang\" must be a number.", "/roof/overhang");
        if (!readOptional(*it, "parapet", roof.parapet)) return refused("\"parapet\" must be a number.", "/roof/parapet");
        out.style.roof = roof;
    }
    if (auto it = json.find("railing"); it != json.end()) {
        if (!it->is_object() || !onlyKeys(*it, {"style"}, bad)) return refused("The field \"railing\" must be an object with a \"style\".", "/railing");
        auto s = it->find("style");
        if (s == it->end() || !s->is_string()) return refused("The railing \"style\" is missing or not text.", "/railing/style");
        out.style.railingStyle = s->get<std::string>();
    }
    if (auto it = json.find("windows"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"windows\" must be an object.", "/windows");
        if (!onlyKeys(*it, {"frame", "casing", "sill", "casing_profile"}, bad)) {
            return refused("The field \"" + bad + "\" is not part of the format.", "/windows/" + bad);
        }
        StyleWindows w;
        if (!readOptional(*it, "frame", w.frame)) return refused("\"frame\" must be true or false.", "/windows/frame");
        if (!readOptional(*it, "casing", w.casing)) return refused("\"casing\" must be true or false.", "/windows/casing");
        if (!readOptional(*it, "sill", w.sill)) return refused("\"sill\" must be true or false.", "/windows/sill");
        if (!readOptional(*it, "casing_profile", w.casingProfile)) return refused("\"casing_profile\" must be text.", "/windows/casing_profile");
        out.style.windows = w;
    }
    if (auto it = json.find("weathering"); it != json.end()) {
        StyleWeathering w;
        if (it->is_null()) {
            w.off = true;
        } else {
            if (!it->is_object()) return refused("The field \"weathering\" must be an object or null.", "/weathering");
            if (!onlyKeys(*it, {"amount", "dirt_height", "streaks", "edge_wear", "seed"}, bad)) {
                return refused("The field \"" + bad + "\" is not part of the format.", "/weathering/" + bad);
            }
            std::optional<double> amount;
            std::optional<double> dirtHeight;
            std::optional<bool> streaks;
            std::optional<bool> edgeWear;
            if (!readOptional(*it, "amount", amount)) return refused("\"amount\" must be a number.", "/weathering/amount");
            if (!readOptional(*it, "dirt_height", dirtHeight)) return refused("\"dirt_height\" must be a number.", "/weathering/dirt_height");
            if (!readOptional(*it, "streaks", streaks)) return refused("\"streaks\" must be true or false.", "/weathering/streaks");
            if (!readOptional(*it, "edge_wear", edgeWear)) return refused("\"edge_wear\" must be true or false.", "/weathering/edge_wear");
            if (amount) w.weathering.amount = *amount;
            if (dirtHeight) w.weathering.dirtHeight = *dirtHeight;
            if (streaks) w.weathering.streaks = *streaks;
            if (edgeWear) w.weathering.edgeWear = *edgeWear;
            if (auto seed = it->find("seed"); seed != it->end()) {
                if (!seed->is_number_integer() || seed->get<long long>() < 0 || seed->get<long long>() > INT32_MAX) {
                    return refused("\"seed\" must be a whole number from 0 to 2147483647.", "/weathering/seed");
                }
                w.weathering.seed = static_cast<int>(seed->get<long long>());
            }
        }
        out.style.weathering = w;
    }
    if (auto it = json.find("decals"); it != json.end()) {
        if (!it->is_array()) return refused("The field \"decals\" must be a list.", "/decals");
        if (it->size() > kMaxStyleDecalRules) return refused("A style may have at most " + std::to_string(kMaxStyleDecalRules) + " decal rules.", "/decals");
        std::vector<StyleDecalRule> rules;
        for (std::size_t i = 0; i < it->size(); ++i) {
            const nlohmann::json& item = (*it)[i];
            const std::string at = "/decals/" + std::to_string(i);
            if (!item.is_object()) return refused("A decal rule must be an object.", at);
            if (!onlyKeys(item, {"rule", "decal", "seed"}, bad)) return refused("The field \"" + bad + "\" is not part of the format.", at + "/" + bad);
            StyleDecalRule rule;
            auto name = item.find("rule");
            if (name == item.end() || !name->is_string()) return refused("The decal \"rule\" is missing or not text.", at + "/rule");
            rule.rule = name->get<std::string>();
            std::optional<std::string> decal;
            if (!readOptional(item, "decal", decal)) return refused("\"decal\" must be text.", at + "/decal");
            if (decal) rule.decal = *decal;
            if (auto seed = item.find("seed"); seed != item.end()) {
                if (!seed->is_number_integer() || seed->get<long long>() < 0 || seed->get<long long>() > INT32_MAX) {
                    return refused("\"seed\" must be a whole number from 0 to 2147483647.", at + "/seed");
                }
                rule.seed = static_cast<unsigned>(seed->get<long long>());
            }
            rules.push_back(std::move(rule));
        }
        out.style.decals = std::move(rules);
    }
    if (auto it = json.find("variation"); it != json.end()) {
        if (!it->is_object()) return refused("The field \"variation\" must be an object.", "/variation");
        if (!onlyKeys(*it, {"wear", "dirt", "random"}, bad)) return refused("The field \"" + bad + "\" is not part of the format.", "/variation/" + bad);
        StyleVariation v;
        if (!readOptional(*it, "wear", v.wear)) return refused("\"wear\" must be a number.", "/variation/wear");
        if (!readOptional(*it, "dirt", v.dirt)) return refused("\"dirt\" must be a number.", "/variation/dirt");
        if (!readOptional(*it, "random", v.random)) return refused("\"random\" must be a number.", "/variation/random");
        out.style.variation = v;
    }
    if (const Status s = checkStyle(out.style); !s.ok()) return refused(s.message);
    return out;
}

// Reads one style file.
StyleParse readStyleFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        StyleParse r;
        r.status = fail(ErrorCode::CannotRead, "The style file " + file.filename().string() + " could not be opened.");
        return r;
    }
    std::ostringstream text;
    text << in.rdbuf();
    StyleParse parsed = parseStyle(text.str());
    if (parsed.status.ok() && styleFileName(parsed.style.id) != file.filename().string()) {
        return refused("The file name must be " + styleFileName(parsed.style.id) + " for the style " + parsed.style.id + ".");
    }
    return parsed;
}

namespace {

// Adds the styles of one folder to a list, marking them as samples or not.
void readFolderInto(StyleList& list, const fs::path& folder, bool sample)
{
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) return;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc)) continue;
        const std::string name = it->path().filename().string();
        if (name.size() > kStyleFileSuffix.size() &&
            name.compare(name.size() - kStyleFileSuffix.size(), kStyleFileSuffix.size(), kStyleFileSuffix) == 0) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        StyleParse parsed = readStyleFile(file);
        const std::string name = file.filename().string();
        if (!parsed.status.ok()) {
            list.refused.emplace_back(name, parsed.status);
            continue;
        }
        if (findStyle(list, parsed.style.id) != nullptr) {
            list.refused.emplace_back(name, fail(ErrorCode::AlreadyExists, "The style id \"" + parsed.style.id + "\" is already taken."));
            continue;
        }
        list.styles.push_back({std::move(parsed.style), sample});
    }
}

}

// Reads the sample styles, then the user's.
StyleList listStyles(const fs::path& samplesFolder, const fs::path& userFolder)
{
    StyleList list;
    readFolderInto(list, samplesFolder, true);
    readFolderInto(list, userFolder, false);
    return list;
}

// Finds a style by id.
const Style* findStyle(const StyleList& list, std::string_view id)
{
    for (const StyleEntry& e : list.styles) {
        if (e.style.id == id) return &e.style;
    }
    return nullptr;
}

// The user's styles folder of a library.
fs::path libraryStylesFolder(const fs::path& libraryRoot)
{
    return libraryRoot / std::string(kLibraryStylesFolder);
}

// Saves a style file in the user's folder.
Status saveUserStyle(const fs::path& userFolder, const fs::path& samplesFolder, const Style& style, bool overwrite)
{
    if (const Status s = checkStyle(style); !s.ok()) return s;
    const StyleList samples = listStyles(samplesFolder, {});
    if (findStyle(samples, style.id) != nullptr) {
        return fail(ErrorCode::AlreadyExists, "The style id " + style.id + " belongs to a style that ships with Plynth. Pick another id.");
    }
    std::error_code ec;
    const fs::path file = userFolder / styleFileName(style.id);
    if (!overwrite && fs::exists(file, ec)) {
        return fail(ErrorCode::AlreadyExists, "There is already a style " + style.id + ". Use --overwrite to replace it.");
    }
    fs::create_directories(userFolder, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The styles folder could not be made.");
    return fileio::writeAtomic(file, styleToJson(style));
}

// Removes a user style file.
Status removeUserStyle(const fs::path& userFolder, const fs::path& samplesFolder, std::string_view id)
{
    const StyleList samples = listStyles(samplesFolder, {});
    if (findStyle(samples, id) != nullptr) {
        return fail(ErrorCode::InvalidValue, "The style " + std::string(id) + " ships with Plynth and cannot be removed.");
    }
    std::error_code ec;
    const fs::path file = userFolder / styleFileName(id);
    if (!fs::is_regular_file(file, ec)) return fail(ErrorCode::NotFound, "There is no saved style " + std::string(id) + ".");
    fs::remove(file, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The style file could not be removed.");
    return {};
}

}
