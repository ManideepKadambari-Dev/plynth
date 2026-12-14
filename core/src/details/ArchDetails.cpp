#include "plynth/core/ArchDetails.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <cmath>
#include <set>
#include <string>

namespace plynth {

namespace {

constexpr double kMinBevelTurnDegrees = 20.0;
constexpr double kBevelEdgeFactor = 2.5;
constexpr double kPi = 3.14159265358979323846;

// Says whether a text is a catalog or registry name: letters, digits, "_" and "-", at most 128 characters.
bool validName(std::string_view name)
{
    if (name.empty() || name.size() > 128) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

// Says whether a text is a well formed profile id: lower case letters, digits and "_", starting with a letter.
bool validProfileId(std::string_view id)
{
    if (id.empty() || id.size() > 64 || id.front() < 'a' || id.front() > 'z') return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool within(double value, double low, double high)
{
    return std::isfinite(value) && value >= low - 1e-9 && value <= high + 1e-9;
}

// The text in lower case.
std::string lower(std::string_view text)
{
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// Says whether the text holds any of the words.
template <std::size_t N>
bool holdsAny(const std::string& text, const std::array<std::string_view, N>& words)
{
    return std::any_of(words.begin(), words.end(), [&text](std::string_view w) { return text.find(w) != std::string::npos; });
}

// A failure at a place under path.
Status refused(const std::string& message, const std::string& path, const char* tail)
{
    return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + tail);
}

}

// The asset field of one detail role.
std::optional<PartAsset>* detailAssetField(PlanDetails& details, std::string_view role)
{
    if (role == kSkirtingRole) return &details.skirtingAsset;
    if (role == kCorniceRole) return &details.corniceAsset;
    if (role == kCasingRole) return &details.casingAsset;
    if (role == kSillRole) return &details.sillAsset;
    if (role == kCopingRole) return &details.copingAsset;
    if (role == kSlabEdgeRole) return &details.slabEdgeAsset;
    return nullptr;
}

const std::optional<PartAsset>* detailAssetField(const PlanDetails& details, std::string_view role)
{
    return detailAssetField(const_cast<PlanDetails&>(details), role);
}

// The name of a bevel class.
std::string_view bevelClassName(BevelClass bevelClass)
{
    switch (bevelClass) {
    case BevelClass::Metal: return "metal";
    case BevelClass::Glass: return "glass";
    case BevelClass::Timber: return "timber";
    case BevelClass::Plaster: return "plaster";
    case BevelClass::Brick: return "brick";
    case BevelClass::Tile: return "tile";
    case BevelClass::Stone: return "stone";
    case BevelClass::Concrete: return "concrete";
    case BevelClass::Other: return "other";
    }
    return "other";
}

// Works out what a material is made of from the words in its id.
BevelClass bevelClassOf(std::string_view materialId)
{
    const std::string id = lower(materialId);
    if (id.empty()) return BevelClass::Other;
    static constexpr std::array<std::string_view, 9> metal{"steel", "metal", "alumin", "iron", "brass", "copper", "zinc", "chrome", "bronze"};
    static constexpr std::array<std::string_view, 2> glass{"glass", "glazing"};
    static constexpr std::array<std::string_view, 11> timber{"wood", "oak", "pine", "timber", "walnut", "plank", "teak", "birch", "maple", "cedar", "bamboo"};
    static constexpr std::array<std::string_view, 8> stone{"stone", "marble", "granite", "slate", "limestone", "sandstone", "travertine", "terrazzo"};
    static constexpr std::array<std::string_view, 2> concrete{"concrete", "cement"};
    static constexpr std::array<std::string_view, 1> brick{"brick"};
    static constexpr std::array<std::string_view, 3> tile{"tile", "ceramic", "porcelain"};
    static constexpr std::array<std::string_view, 5> plaster{"paint", "plaster", "render", "stucco", "gypsum"};
    if (holdsAny(id, metal)) return BevelClass::Metal;
    if (holdsAny(id, glass)) return BevelClass::Glass;
    if (holdsAny(id, timber)) return BevelClass::Timber;
    if (holdsAny(id, stone)) return BevelClass::Stone;
    if (holdsAny(id, concrete)) return BevelClass::Concrete;
    if (holdsAny(id, brick)) return BevelClass::Brick;
    if (holdsAny(id, tile)) return BevelClass::Tile;
    if (holdsAny(id, plaster)) return BevelClass::Plaster;
    return BevelClass::Other;
}

// How far the edges of a material class are rounded.
double materialBevel(BevelClass bevelClass)
{
    switch (bevelClass) {
    case BevelClass::Metal: return kMetalBevel;
    case BevelClass::Glass: return kGlassBevel;
    case BevelClass::Timber: return kTimberBevel;
    case BevelClass::Plaster: return kPlasterBevel;
    case BevelClass::Brick: return kBrickBevel;
    case BevelClass::Tile: return kTileBevel;
    case BevelClass::Stone: return kStoneBevel;
    case BevelClass::Concrete: return kConcreteBevel;
    case BevelClass::Other: return kOtherBevel;
    }
    return kOtherBevel;
}

// The rounding of a trim profile in a material.
double trimBevel(std::string_view materialId)
{
    return std::min(materialBevel(bevelClassOf(materialId)), kMaxTrimBevel);
}

// Cuts the outer corners of a profile outline with a small chamfer.
std::vector<Vec2> bevelledOutline(const std::vector<Vec2>& outline, double size, bool keepBottom, bool keepTop)
{
    if (!(size > 1e-5) || outline.size() < 3) return outline;
    double top = outline.front().y;
    for (const Vec2& p : outline) top = std::max(top, p.y);
    const double minTurn = std::cos(kMinBevelTurnDegrees * kPi / 180.0);
    const std::size_t n = outline.size();
    std::vector<Vec2> out;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 prev = outline[(i + n - 1) % n];
        const Vec2 cur = outline[i];
        const Vec2 next = outline[(i + 1) % n];
        const Vec2 a{cur.x - prev.x, cur.y - prev.y};
        const Vec2 b{next.x - cur.x, next.y - cur.y};
        const double la = std::hypot(a.x, a.y);
        const double lb = std::hypot(b.x, b.y);
        const bool held = cur.x <= 1e-6 || (keepBottom && cur.y <= 1e-6) || (keepTop && cur.y >= top - 1e-6);
        bool cut = !held && la >= kBevelEdgeFactor * size && lb >= kBevelEdgeFactor * size;
        if (cut) {
            const double turnsLeft = a.x * b.y - a.y * b.x;
            const double cosTurn = (a.x * b.x + a.y * b.y) / (la * lb);
            cut = turnsLeft > 1e-15 && cosTurn < minTurn;
        }
        if (!cut) {
            out.push_back(cur);
            continue;
        }
        out.push_back({cur.x - a.x / la * size, cur.y - a.y / la * size});
        out.push_back({cur.x + b.x / lb * size, cur.y + b.y / lb * size});
    }
    return out;
}

// The built-in rule for skirting or a cornice in a room type.
bool builtInRoomTrim(const std::optional<std::string>& roomType, TrimKind kind)
{
    if (kind != TrimKind::Skirting && kind != TrimKind::Cornice) return true;
    if (!roomType) return true;
    static const std::set<std::string> bare{"bathroom", "washroom", "toilet", "wc", "shower", "ensuite", "laundry",
                                            "utility", "storage", "garage", "plant", "store"};
    return bare.count(lower(*roomType)) == 0;
}

// The plan's entry for a room type.
const RoomTypeTrim* findRoomTypeTrim(const PlanDetails& details, std::string_view roomType)
{
    for (const RoomTypeTrim& entry : details.roomTypes) {
        if (entry.roomType == roomType) return &entry;
    }
    return nullptr;
}

// Whether rooms of a type get skirting or a cornice.
bool roomGetsTrim(const PlanDetails& details, const std::optional<std::string>& roomType, TrimKind kind)
{
    if (roomType && (kind == TrimKind::Skirting || kind == TrimKind::Cornice)) {
        if (const RoomTypeTrim* entry = findRoomTypeTrim(details, *roomType)) {
            const std::optional<bool>& own = kind == TrimKind::Skirting ? entry->skirting : entry->cornice;
            if (own) return *own;
        }
    }
    return builtInRoomTrim(roomType, kind);
}

// Checks the details.
Status checkPlanDetails(const PlanDetails& details, const std::string& path)
{
    const CopingDetail& c = details.coping;
    if (!within(c.thickness, kMinCopingThickness, kMaxCopingThickness)) {
        return refused("The coping thickness must be from 0.02 to 0.3 m.", path, "/coping/thickness");
    }
    if (!within(c.overhang, kMinCopingOverhang, kMaxCopingOverhang)) {
        return refused("The coping overhang must be from 0 to 0.3 m.", path, "/coping/overhang");
    }
    if (c.material && !validName(*c.material)) {
        return refused("The coping material \"" + *c.material + "\" is not a valid name.", path, "/coping/material");
    }
    const SlabEdgeDetail& e = details.slabEdge;
    if (!validProfileId(e.profile)) {
        return refused("The slab edge profile must use lower case letters, digits and \"_\" and start with a letter.", path,
                       "/slab_edge/profile");
    }
    if (!within(e.height, kMinSlabEdgeHeight, kMaxSlabEdgeHeight)) {
        return refused("The slab edge height must be from 0.05 to 1 m.", path, "/slab_edge/height");
    }
    if (!within(e.depth, kMinSlabEdgeDepth, kMaxSlabEdgeDepth)) {
        return refused("The slab edge depth must be from 0.005 to 0.3 m.", path, "/slab_edge/depth");
    }
    if (e.material && !validName(*e.material)) {
        return refused("The slab edge material \"" + *e.material + "\" is not a valid name.", path, "/slab_edge/material");
    }
    for (std::string_view role : {kSkirtingRole, kCorniceRole, kCasingRole, kSillRole, kCopingRole, kSlabEdgeRole}) {
        const std::optional<PartAsset>* asset = detailAssetField(details, role);
        if (!asset || !*asset) continue;
        const std::string at = path.empty() ? std::string() : path + "/assets/" + std::string(role);
        if (Status s = checkPartAssetValues(**asset, at); !s.ok()) return s;
    }
    std::set<std::string> seen;
    for (std::size_t i = 0; i < details.roomTypes.size(); ++i) {
        const RoomTypeTrim& entry = details.roomTypes[i];
        const std::string at = "/room_types/" + std::to_string(i) + "/room_type";
        if (!validName(entry.roomType)) {
            return refused("The room type \"" + entry.roomType + "\" is not a valid name.", path, at.c_str());
        }
        if (!seen.insert(entry.roomType).second) {
            return refused("The room type " + entry.roomType + " is listed more than once.", path, at.c_str());
        }
    }
    return {};
}

// True when the details are the defaults.
bool isDefaultDetails(const PlanDetails& details)
{
    return details == PlanDetails{};
}

// The details a style preset brings.
std::optional<PlanDetails> styleDetails(std::string_view styleId, const PlanDetails& current)
{
    PlanDetails out = current;
    if (styleId == "modern") {
        out.coping.enabled = true;
        out.slabEdge.enabled = true;
        out.slabEdge.profile = "slab_edge";
        return out;
    }
    if (styleId == "cottage") {
        out.coping.enabled = true;
        out.coping.overhang = 0.06;
        out.slabEdge.enabled = false;
        return out;
    }
    if (styleId == "industrial") {
        out.coping.enabled = false;
        out.slabEdge.enabled = false;
        return out;
    }
    return std::nullopt;
}

}
