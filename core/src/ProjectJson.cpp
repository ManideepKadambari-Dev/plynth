#include "plynth/core/ProjectJson.h"

#include "NewerFile.h"

#include "plynth/core/ArchDetails.h"
#include "plynth/core/LightFixtures.h"
#include "plynth/core/MaterialDefaults.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace plynth {

namespace {

// Thrown inside this file when the JSON breaks a rule. Caught at the reader boundary.
struct ReadError {
    Status status;
};

// Stops reading with a BadFile error at a JSON pointer.
[[noreturn]] void refuse(const std::string& message, const std::string& where)
{
    throw ReadError{fail(ErrorCode::BadFile, message, where)};
}

// The JSON pointer of a key inside an object at a pointer.
std::string child(const std::string& where, const std::string& key)
{
    return where + "/" + key;
}

// Requires an object and refuses keys that are not in the allowed list.
const Json& expectObject(const Json& j, const std::string& where, std::initializer_list<const char*> allowed)
{
    if (!j.is_object()) refuse("This value must be an object.", where);
    for (auto it = j.begin(); it != j.end(); ++it) {
        bool known = false;
        for (const char* key : allowed) known = known || it.key() == key;
        if (!known) refuse("The field \"" + it.key() + "\" is not part of the format.", child(where, it.key()));
    }
    return j;
}

// Reads a required string.
std::string getString(const Json& obj, const char* key, const std::string& where)
{
    auto it = obj.find(key);
    if (it == obj.end()) refuse(std::string("The field \"") + key + "\" is missing.", child(where, key));
    if (!it->is_string()) refuse("This value must be text.", child(where, key));
    return it->get<std::string>();
}

// Reads a string that may be missing or null.
std::optional<std::string> getOptionalString(const Json& obj, const char* key, const std::string& where)
{
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return std::nullopt;
    if (!it->is_string()) refuse("This value must be text or null.", child(where, key));
    return it->get<std::string>();
}

// Reads a number that is present. null is refused because a non finite number is written as null.
double numberAt(const Json& value, const std::string& where)
{
    if (!value.is_number()) refuse("This value must be a number.", where);
    const double d = value.get<double>();
    if (!std::isfinite(d)) refuse("This number is not finite.", where);
    return d;
}

// Reads a required number.
double getNumber(const Json& obj, const char* key, const std::string& where)
{
    auto it = obj.find(key);
    if (it == obj.end()) refuse(std::string("The field \"") + key + "\" is missing.", child(where, key));
    return numberAt(*it, child(where, key));
}

// Reads a number that may be missing, which gives the default.
double getNumberOr(const Json& obj, const char* key, const std::string& where, double fallback)
{
    auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    return numberAt(*it, child(where, key));
}

// Reads a number that may be missing or null.
std::optional<double> getOptionalNumber(const Json& obj, const char* key, const std::string& where)
{
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return std::nullopt;
    return numberAt(*it, child(where, key));
}

// Reads a true or false value that may be missing, which gives the default.
bool getBoolOr(const Json& obj, const char* key, const std::string& where, bool fallback)
{
    auto it = obj.find(key);
    if (it == obj.end()) return fallback;
    if (!it->is_boolean()) refuse("This value must be true or false.", child(where, key));
    return it->get<bool>();
}

// Reads an array, which must be present when required.
const Json* getArray(const Json& obj, const char* key, const std::string& where, bool required)
{
    auto it = obj.find(key);
    if (it == obj.end()) {
        if (required) refuse(std::string("The field \"") + key + "\" is missing.", child(where, key));
        return nullptr;
    }
    if (!it->is_array()) refuse("This value must be a list.", child(where, key));
    return &*it;
}

// Reads every item of an optional array with a reader function.
template <typename Item, typename Reader>
std::vector<Item> readList(const Json& obj, const char* key, const std::string& where, Reader reader)
{
    std::vector<Item> items;
    const Json* array = getArray(obj, key, where, false);
    if (!array) return items;
    for (std::size_t i = 0; i < array->size(); ++i) {
        items.push_back(reader((*array)[i], child(child(where, key), std::to_string(i))));
    }
    return items;
}

// Reads one position on the plan.
PlanXY readXY(const Json& j, const std::string& where)
{
    expectObject(j, where, {"x", "y"});
    return PlanXY{getNumber(j, "x", where), getNumber(j, "y", where)};
}

// Reads a list of positions, which must be present when required.
std::vector<PlanXY> readXYList(const Json& obj, const char* key, const std::string& where, bool required)
{
    if (required) getArray(obj, key, where, true);
    return readList<PlanXY>(obj, key, where, readXY);
}

// The part asset helpers, defined below with the other look helpers.
std::optional<PartAsset> readOptionalPartAsset(const Json& obj, const char* key, const std::string& where);
Json partAssetToJson(const PartAsset& asset);

// Reads the grid of a curtain wall.
CurtainGrid readCurtain(const Json& j, const std::string& where)
{
    expectObject(j, where, {"mullion_spacing", "transom_spacing", "mullion_width", "mullion_depth", "frame_material",
                            "glass_material", "mullion_asset", "panel_asset"});
    CurtainGrid g;
    g.mullionSpacing = getNumberOr(j, "mullion_spacing", where, g.mullionSpacing);
    g.transomSpacing = getNumberOr(j, "transom_spacing", where, g.transomSpacing);
    g.mullionWidth = getNumberOr(j, "mullion_width", where, g.mullionWidth);
    g.mullionDepth = getNumberOr(j, "mullion_depth", where, g.mullionDepth);
    g.frameMaterial = getOptionalString(j, "frame_material", where);
    g.glassMaterial = getOptionalString(j, "glass_material", where);
    g.mullionAsset = readOptionalPartAsset(j, "mullion_asset", where);
    g.panelAsset = readOptionalPartAsset(j, "panel_asset", where);
    return g;
}

// Reads a side that may be missing or null.
std::optional<WallSide> getOptionalSide(const Json& j, const std::string& where)
{
    const auto name = getOptionalString(j, "side", where);
    if (!name) return std::nullopt;
    const auto side = wallSideFromName(*name);
    if (!side) refuse("The side must be \"left\" or \"right\".", child(where, "side"));
    return *side;
}

// Reads one cladding zone of a wall.
CladdingZone readCladding(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "side", "start", "end", "bottom", "top", "depth", "material"});
    CladdingZone c;
    c.id = getString(j, "id", where);
    const auto side = wallSideFromName(getString(j, "side", where));
    if (!side) refuse("The side must be \"left\" or \"right\".", child(where, "side"));
    c.side = *side;
    c.start = getNumber(j, "start", where);
    c.end = getNumber(j, "end", where);
    c.bottom = getNumber(j, "bottom", where);
    c.top = getNumber(j, "top", where);
    c.depth = getNumberOr(j, "depth", where, kDefaultCladdingDepth);
    c.material = getString(j, "material", where);
    return c;
}

// Reads one point.
Point readPoint(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "x", "y", "corner_radius"});
    Point p;
    p.id = getString(j, "id", where);
    p.x = getNumber(j, "x", where);
    p.y = getNumber(j, "y", where);
    p.cornerRadius = getNumberOr(j, "corner_radius", where, 0.0);
    return p;
}

// Reads the half-timber framing of a wall.
HalfTimber readHalfTimber(const Json& j, const std::string& where)
{
    expectObject(j, where, {"side", "pattern", "spacing", "member_width", "depth", "bottom", "top", "material", "asset"});
    HalfTimber t;
    t.side = getOptionalSide(j, where);
    if (j.contains("pattern")) t.pattern = getString(j, "pattern", where);
    t.spacing = getNumberOr(j, "spacing", where, t.spacing);
    t.memberWidth = getNumberOr(j, "member_width", where, t.memberWidth);
    t.depth = getNumberOr(j, "depth", where, t.depth);
    t.bottom = getNumberOr(j, "bottom", where, t.bottom);
    t.top = getOptionalNumber(j, "top", where);
    t.material = getOptionalString(j, "material", where);
    t.asset = readOptionalPartAsset(j, "asset", where);
    return t;
}

// Reads the log settings of a log wall.
LogWall readLogWall(const Json& j, const std::string& where)
{
    expectObject(j, where, {"profile", "size", "overhang", "notch", "material", "corner_asset"});
    LogWall l;
    if (j.contains("profile")) l.profile = getString(j, "profile", where);
    l.size = getNumberOr(j, "size", where, l.size);
    l.overhang = getNumberOr(j, "overhang", where, l.overhang);
    if (j.contains("notch")) l.notch = getString(j, "notch", where);
    l.material = getOptionalString(j, "material", where);
    l.cornerAsset = readOptionalPartAsset(j, "corner_asset", where);
    return l;
}

// Reads the false ceiling of a room.
FalseCeiling readFalseCeiling(const Json& j, const std::string& where)
{
    expectObject(j, where, {"style", "drop", "border", "step", "cove_light", "coffer_size", "material", "asset"});
    FalseCeiling c;
    if (j.contains("style")) c.style = getString(j, "style", where);
    c.drop = getNumberOr(j, "drop", where, c.drop);
    c.border = getNumberOr(j, "border", where, c.border);
    c.step = getNumberOr(j, "step", where, c.step);
    c.coveLight = getBoolOr(j, "cove_light", where, c.coveLight);
    c.cofferSize = getNumberOr(j, "coffer_size", where, c.cofferSize);
    c.material = getOptionalString(j, "material", where);
    c.asset = readOptionalPartAsset(j, "asset", where);
    return c;
}

// Reads one wall.
Wall readWall(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "from", "to", "thickness", "height", "bulge", "material_inside", "material_outside", "cladding",
                            "kind", "beam", "curtain", "half_timber", "log", "lean", "batter"});
    Wall w;
    w.id = getString(j, "id", where);
    w.from = getString(j, "from", where);
    w.to = getString(j, "to", where);
    w.thickness = getNumberOr(j, "thickness", where, kDefaultWallThickness);
    w.height = getOptionalNumber(j, "height", where);
    w.bulge = getNumberOr(j, "bulge", where, 0.0);
    w.materialInside = getOptionalString(j, "material_inside", where);
    w.materialOutside = getOptionalString(j, "material_outside", where);
    w.cladding = readList<CladdingZone>(j, "cladding", where, readCladding);
    if (j.contains("kind")) {
        const auto kind = wallKindFromName(getString(j, "kind", where));
        if (!kind) refuse("The wall kind must be \"solid\", \"open\", \"curtain\" or \"log\".", child(where, "kind"));
        w.kind = *kind;
    }
    w.beam = getOptionalNumber(j, "beam", where);
    if (auto cit = j.find("curtain"); cit != j.end() && !cit->is_null()) w.curtain = readCurtain(*cit, child(where, "curtain"));
    if (auto hit = j.find("half_timber"); hit != j.end() && !hit->is_null()) w.halfTimber = readHalfTimber(*hit, child(where, "half_timber"));
    if (auto lit = j.find("log"); lit != j.end() && !lit->is_null()) w.log = readLogWall(*lit, child(where, "log"));
    w.lean = getNumberOr(j, "lean", where, 0.0);
    w.batter = getNumberOr(j, "batter", where, 0.0);
    return w;
}

// Reads one room.
Room readRoom(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "type", "walls", "floor_material", "wall_material", "ceiling_material",
                            "false_ceiling", "interior_style", "level_offset", "ceiling_height", "gallery_railing",
                            "gallery_railing_style"});
    Room r;
    r.id = getString(j, "id", where);
    r.type = getOptionalString(j, "type", where);
    const Json* walls = getArray(j, "walls", where, true);
    for (std::size_t i = 0; i < walls->size(); ++i) {
        const std::string at = child(child(where, "walls"), std::to_string(i));
        if (!(*walls)[i].is_string()) refuse("This value must be text.", at);
        r.walls.push_back((*walls)[i].get<std::string>());
    }
    r.floorMaterial = getOptionalString(j, "floor_material", where);
    r.wallMaterial = getOptionalString(j, "wall_material", where);
    r.ceilingMaterial = getOptionalString(j, "ceiling_material", where);
    if (auto fit = j.find("false_ceiling"); fit != j.end() && !fit->is_null()) r.falseCeiling = readFalseCeiling(*fit, child(where, "false_ceiling"));
    r.interiorStyle = getOptionalString(j, "interior_style", where);
    r.levelOffset = getNumberOr(j, "level_offset", where, 0.0);
    r.ceilingHeight = getOptionalNumber(j, "ceiling_height", where);
    r.galleryRailing = getBoolOr(j, "gallery_railing", where, true);
    r.galleryRailingStyle = getOptionalString(j, "gallery_railing_style", where);
    return r;
}

// Reads a true or false value that may be missing or null.
std::optional<bool> getOptionalBool(const Json& obj, const char* key, const std::string& where)
{
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return std::nullopt;
    if (!it->is_boolean()) refuse("This value must be true, false or null.", child(where, key));
    return it->get<bool>();
}

// Reads the frame and trim settings of one opening.
OpeningTrim readOpeningTrim(const Json& j, const std::string& where)
{
    expectObject(j, where, {"frame", "casing", "sill", "casing_profile"});
    OpeningTrim t;
    t.frame = getOptionalBool(j, "frame", where);
    t.casing = getOptionalBool(j, "casing", where);
    t.sill = getOptionalBool(j, "sill", where);
    t.casingProfile = getOptionalString(j, "casing_profile", where);
    return t;
}

// Reads the surround of one opening.
OpeningSurround readSurround(const Json& j, const std::string& where)
{
    expectObject(j, where, {"depth", "width", "side", "profile", "bottom", "material", "asset"});
    OpeningSurround s;
    s.depth = getNumberOr(j, "depth", where, s.depth);
    s.width = getNumberOr(j, "width", where, s.width);
    if (const auto name = getOptionalString(j, "side", where)) {
        const auto side = wallSideFromName(*name);
        if (!side) refuse("The side must be \"left\" or \"right\".", child(where, "side"));
        s.side = *side;
    }
    s.profile = getOptionalString(j, "profile", where);
    s.bottom = getBoolOr(j, "bottom", where, true);
    s.material = getOptionalString(j, "material", where);
    s.asset = readOptionalPartAsset(j, "asset", where);
    return s;
}

// Reads the jali pattern of one opening.
JaliFill readJali(const Json& j, const std::string& where)
{
    expectObject(j, where, {"pattern", "image", "thickness", "depth", "asset"});
    JaliFill f;
    if (j.contains("pattern")) f.pattern = getString(j, "pattern", where);
    f.image = getOptionalString(j, "image", where);
    f.thickness = getNumberOr(j, "thickness", where, f.thickness);
    f.depth = getNumberOr(j, "depth", where, f.depth);
    f.asset = readOptionalPartAsset(j, "asset", where);
    return f;
}

// Reads one opening.
Opening readOpening(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "wall", "offset", "type", "shape", "width", "height", "sill", "hinge", "swing", "frame",
                            "auto_frame", "fill", "fit", "trim", "depth", "surround", "corner", "corner_post",
                            "corner_post_asset", "jali", "steps_asset"});
    Opening o;
    o.id = getString(j, "id", where);
    o.wall = getString(j, "wall", where);
    o.offset = getNumber(j, "offset", where);
    const auto type = openingTypeFromName(getString(j, "type", where));
    if (!type) refuse("The opening type must be \"door\", \"window\" or \"plain\".", child(where, "type"));
    o.type = *type;
    if (j.contains("shape")) o.shape = getString(j, "shape", where);
    o.width = getNumber(j, "width", where);
    o.height = getNumber(j, "height", where);
    o.sill = getNumberOr(j, "sill", where, 0.0);
    if (j.contains("hinge")) {
        const auto hinge = hingeEndFromName(getString(j, "hinge", where));
        if (!hinge) refuse("The hinge must be \"start\" or \"end\".", child(where, "hinge"));
        o.hinge = *hinge;
    }
    if (j.contains("swing")) {
        const auto swing = wallSideFromName(getString(j, "swing", where));
        if (!swing) refuse("The swing must be \"left\" or \"right\".", child(where, "swing"));
        o.swing = *swing;
    }
    o.frame = getOptionalString(j, "frame", where);
    o.autoFrame = getBoolOr(j, "auto_frame", where, true);
    o.fill = getOptionalString(j, "fill", where);
    if (j.contains("fit")) {
        const auto fit = openingFitFromName(getString(j, "fit", where));
        if (!fit) refuse("The fit must be \"stretch\", \"keep_proportions\", \"repeat\" or \"leaf_only\".", child(where, "fit"));
        o.fit = *fit;
    }
    if (auto tit = j.find("trim"); tit != j.end()) o.trim = readOpeningTrim(*tit, child(where, "trim"));
    o.depth = getOptionalNumber(j, "depth", where);
    if (auto sit = j.find("surround"); sit != j.end() && !sit->is_null()) o.surround = readSurround(*sit, child(where, "surround"));
    o.corner = getBoolOr(j, "corner", where, false);
    o.cornerPost = getOptionalNumber(j, "corner_post", where);
    o.cornerPostAsset = readOptionalPartAsset(j, "corner_post_asset", where);
    o.stepsAsset = readOptionalPartAsset(j, "steps_asset", where);
    if (auto jit = j.find("jali"); jit != j.end() && !jit->is_null()) o.jali = readJali(*jit, child(where, "jali"));
    return o;
}

// Reads the generator of an item.
GeneratorUse readGeneratorUse(const Json& j, const std::string& where)
{
    expectObject(j, where, {"name", "params"});
    GeneratorUse g;
    g.name = getString(j, "name", where);
    auto pit = j.find("params");
    if (pit == j.end()) refuse("The field \"params\" is missing.", child(where, "params"));
    const std::string at = child(where, "params");
    if (!pit->is_object()) refuse("This value must be an object.", at);
    for (auto it = pit->begin(); it != pit->end(); ++it) {
        const std::string vat = child(at, it.key());
        GeneratorParamValue v;
        v.id = it.key();
        if (it->is_number()) v.value = GeneratorValue{numberAt(*it, vat)};
        else if (it->is_boolean()) v.value = GeneratorValue{it->get<bool>()};
        else if (it->is_string()) v.value = GeneratorValue{it->get<std::string>()};
        else if (it->is_null()) v.value = GeneratorValue{std::string()};
        else refuse("This value must be a number, true or false, text or null.", vat);
        g.params.push_back(std::move(v));
    }
    std::sort(g.params.begin(), g.params.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return g;
}

// Reads a list of library materials on slots, "materials" of an item or a stair asset.
std::vector<ItemMaterial> readLookMaterials(const Json& j, const std::string& where)
{
    return readList<ItemMaterial>(j, "materials", where, [](const Json& m, const std::string& at) {
        expectObject(m, at, {"slot", "material"});
        return ItemMaterial{getString(m, "slot", at), getString(m, "material", at)};
    });
}

// Reads a list of hidden part names, "hidden_parts" of an item or a stair asset.
std::vector<std::string> readLookParts(const Json& j, const std::string& where)
{
    std::vector<std::string> out;
    if (const Json* parts = getArray(j, "hidden_parts", where, false)) {
        for (std::size_t i = 0; i < parts->size(); ++i) {
            const std::string at = child(child(where, "hidden_parts"), std::to_string(i));
            if (!(*parts)[i].is_string()) refuse("This value must be text.", at);
            out.push_back((*parts)[i].get<std::string>());
        }
    }
    return out;
}

// A list of library materials as JSON.
Json lookMaterialsToJson(const std::vector<ItemMaterial>& list)
{
    Json materials = Json::array();
    for (const ItemMaterial& m : list) {
        Json jm = Json::object();
        jm["slot"] = m.slot;
        jm["material"] = m.material;
        materials.push_back(std::move(jm));
    }
    return materials;
}

// A list of hidden part names as JSON.
Json lookPartsToJson(const std::vector<std::string>& list)
{
    Json hidden = Json::array();
    for (const std::string& part : list) hidden.push_back(part);
    return hidden;
}

// Reads the catalog asset of a part: the stair asset without its top step.
PartAsset readPartAsset(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "size", "materials", "hidden_parts"});
    PartAsset a;
    a.id = getString(j, "id", where);
    auto sit = j.find("size");
    if (sit == j.end()) refuse("The field \"size\" is missing.", child(where, "size"));
    const std::string at = child(where, "size");
    expectObject(*sit, at, {"width", "depth", "height"});
    a.size.width = getNumber(*sit, "width", at);
    a.size.depth = getNumber(*sit, "depth", at);
    a.size.height = getNumber(*sit, "height", at);
    a.materials = readLookMaterials(j, where);
    a.hiddenParts = readLookParts(j, where);
    return a;
}

// Reads a part asset that may be missing or null.
std::optional<PartAsset> readOptionalPartAsset(const Json& obj, const char* key, const std::string& where)
{
    auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) return std::nullopt;
    return readPartAsset(*it, child(where, key));
}

// A part asset as JSON.
Json partAssetToJson(const PartAsset& asset)
{
    Json ja = Json::object();
    ja["id"] = asset.id;
    Json size = Json::object();
    size["width"] = asset.size.width;
    size["depth"] = asset.size.depth;
    size["height"] = asset.size.height;
    ja["size"] = std::move(size);
    ja["materials"] = lookMaterialsToJson(asset.materials);
    ja["hidden_parts"] = lookPartsToJson(asset.hiddenParts);
    return ja;
}

// Reads one placed item.
Item readItem(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "asset", "room", "x", "y", "z", "rotation", "wall", "size", "generator", "on", "materials",
                            "hidden_parts", "tilt_x", "tilt_y", "on_ceiling", "asset_size"});
    Item it;
    it.id = getString(j, "id", where);
    if (!j.contains("asset")) refuse("The field \"asset\" is missing.", child(where, "asset"));
    it.asset = getOptionalString(j, "asset", where).value_or("");
    if (auto git = j.find("generator"); git != j.end() && !git->is_null()) it.generator = readGeneratorUse(*git, child(where, "generator"));
    if (it.generator && !it.asset.empty()) refuse("An item has an asset or a generator, not both.", child(where, "generator"));
    if (!it.generator && it.asset.empty()) refuse("An item needs an asset or a generator.", child(where, "asset"));
    it.room = getOptionalString(j, "room", where);
    it.x = getNumber(j, "x", where);
    it.y = getNumber(j, "y", where);
    it.z = getNumberOr(j, "z", where, 0.0);
    it.rotation = getNumberOr(j, "rotation", where, 0.0);
    it.wall = getOptionalString(j, "wall", where);
    auto sit = j.find("size");
    if (sit == j.end()) refuse("The field \"size\" is missing.", child(where, "size"));
    const std::string at = child(where, "size");
    expectObject(*sit, at, {"width", "depth", "height"});
    it.size.width = getNumber(*sit, "width", at);
    it.size.depth = getNumber(*sit, "depth", at);
    it.size.height = getNumber(*sit, "height", at);
    if (auto ait = j.find("asset_size"); ait != j.end() && !ait->is_null()) {
        const std::string aat = child(where, "asset_size");
        expectObject(*ait, aat, {"width", "depth", "height"});
        ItemSize library;
        library.width = getNumber(*ait, "width", aat);
        library.depth = getNumber(*ait, "depth", aat);
        library.height = getNumber(*ait, "height", aat);
        it.assetSize = library;
    }
    it.on = getOptionalString(j, "on", where);
    it.tiltX = getNumberOr(j, "tilt_x", where, 0.0);
    it.tiltY = getNumberOr(j, "tilt_y", where, 0.0);
    it.onCeiling = getBoolOr(j, "on_ceiling", where, false);
    it.materials = readLookMaterials(j, where);
    it.hiddenParts = readLookParts(j, where);
    return it;
}

// Reads the asset of a stair.
StairAsset readStairAsset(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "size", "top", "materials", "hidden_parts"});
    StairAsset a;
    a.id = getString(j, "id", where);
    auto sit = j.find("size");
    if (sit == j.end()) refuse("The field \"size\" is missing.", child(where, "size"));
    const std::string at = child(where, "size");
    expectObject(*sit, at, {"width", "depth", "height"});
    a.size.width = getNumber(*sit, "width", at);
    a.size.depth = getNumber(*sit, "depth", at);
    a.size.height = getNumber(*sit, "height", at);
    a.top = getNumber(j, "top", where);
    a.materials = readLookMaterials(j, where);
    a.hiddenParts = readLookParts(j, where);
    return a;
}

// Reads one stair.
Stair readStair(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "type", "x", "y", "rotation", "width", "turn", "material", "rise", "cheeks", "railing", "asset",
                          "to_floor", "landing_start", "landing_end", "down"});
    Stair st;
    st.id = getString(j, "id", where);
    if (j.contains("type")) st.type = getString(j, "type", where);
    st.x = getNumber(j, "x", where);
    st.y = getNumber(j, "y", where);
    st.rotation = getNumberOr(j, "rotation", where, 0.0);
    st.width = getNumberOr(j, "width", where, kDefaultStairWidth);
    if (j.contains("turn")) {
        const auto turn = stairTurnFromName(getString(j, "turn", where));
        if (!turn) refuse("The turn must be \"left\" or \"right\".", child(where, "turn"));
        st.turn = *turn;
    }
    st.material = getOptionalString(j, "material", where);
    st.rise = getOptionalNumber(j, "rise", where);
    st.cheeks = getBoolOr(j, "cheeks", where, false);
    st.railing = getBoolOr(j, "railing", where, true);
    if (auto ait = j.find("asset"); ait != j.end() && !ait->is_null()) st.asset = readStairAsset(*ait, child(where, "asset"));
    st.toFloor = getOptionalString(j, "to_floor", where);
    st.landingStart = getOptionalNumber(j, "landing_start", where);
    st.landingEnd = getOptionalNumber(j, "landing_end", where);
    st.down = getBoolOr(j, "down", where, false);
    return st;
}

// Reads one light marker.
LightMarker readLight(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "kind", "room", "x", "y", "z", "asset", "fixture", "role", "rotation", "lumens", "kelvin", "ies",
                            "ies_brightness", "scenes", "planned"});
    LightMarker l;
    l.id = getString(j, "id", where);
    if (j.contains("kind")) {
        const auto kind = lightKindFromName(getString(j, "kind", where));
        if (!kind) refuse("The light kind must be \"ceiling\", \"wall\" or \"standing\".", child(where, "kind"));
        l.kind = *kind;
    }
    l.room = getOptionalString(j, "room", where);
    l.x = getNumber(j, "x", where);
    l.y = getNumber(j, "y", where);
    l.z = getNumber(j, "z", where);
    l.asset = getOptionalString(j, "asset", where);
    l.fixture = getOptionalString(j, "fixture", where);
    if (const std::optional<std::string> role = getOptionalString(j, "role", where)) {
        l.role = lightRoleFromName(*role);
        if (!l.role) refuse("The light role must be \"main\", \"task\" or \"accent\".", child(where, "role"));
    }
    l.rotation = getNumberOr(j, "rotation", where, 0.0);
    l.lumens = getOptionalNumber(j, "lumens", where);
    l.kelvin = getOptionalNumber(j, "kelvin", where);
    l.ies = getOptionalString(j, "ies", where);
    l.iesBrightness = getBoolOr(j, "ies_brightness", where, false);
    if (auto sit = j.find("scenes"); sit != j.end() && !sit->is_null()) {
        const std::string at = child(where, "scenes");
        if (!sit->is_object()) refuse("This value must be an object of scene levels.", at);
        for (auto it = sit->begin(); it != sit->end(); ++it) l.scenes.push_back({it.key(), numberAt(it.value(), child(at, it.key()))});
        std::sort(l.scenes.begin(), l.scenes.end(), [](const SceneLevel& a, const SceneLevel& b) { return a.scene < b.scene; });
    }
    l.planned = getBoolOr(j, "planned", where, false);
    return l;
}

// Reads one set of roof settings.
RoofSettings readRoofSettings(const Json& j, const std::string& where)
{
    expectObject(j, where, {"type", "pitch", "overhang", "parapet", "direction", "second_pitch", "break_ratio", "ridge_offset", "rise",
                            "eave_lift", "eave_curve", "covering", "rafters"});
    RoofSettings r;
    r.type = getString(j, "type", where);
    r.pitch = getNumberOr(j, "pitch", where, r.pitch);
    r.overhang = getNumberOr(j, "overhang", where, r.overhang);
    r.parapet = getNumberOr(j, "parapet", where, r.parapet);
    r.direction = getOptionalNumber(j, "direction", where);
    r.secondPitch = getNumberOr(j, "second_pitch", where, r.secondPitch);
    r.breakRatio = getNumberOr(j, "break_ratio", where, r.breakRatio);
    r.ridgeOffset = getNumberOr(j, "ridge_offset", where, r.ridgeOffset);
    r.rise = getNumberOr(j, "rise", where, r.rise);
    r.eaveLift = getNumberOr(j, "eave_lift", where, r.eaveLift);
    r.eaveCurve = getNumberOr(j, "eave_curve", where, r.eaveCurve);
    if (auto cit = j.find("covering"); cit != j.end() && !cit->is_null()) {
        const std::string at = child(where, "covering");
        expectObject(*cit, at, {"type", "thickness", "rounding", "material"});
        RoofCovering c;
        if (cit->contains("type")) c.type = getString(*cit, "type", at);
        c.thickness = getNumberOr(*cit, "thickness", at, c.thickness);
        c.rounding = getNumberOr(*cit, "rounding", at, c.rounding);
        c.material = getOptionalString(*cit, "material", at);
        r.covering = c;
    }
    if (auto rit = j.find("rafters"); rit != j.end() && !rit->is_null()) {
        const std::string at = child(where, "rafters");
        expectObject(*rit, at, {"spacing", "width", "depth", "tail", "material", "asset"});
        ExposedRafters e;
        e.spacing = getNumberOr(*rit, "spacing", at, e.spacing);
        e.width = getNumberOr(*rit, "width", at, e.width);
        e.depth = getNumberOr(*rit, "depth", at, e.depth);
        e.tail = getNumberOr(*rit, "tail", at, e.tail);
        e.material = getOptionalString(*rit, "material", at);
        e.asset = readOptionalPartAsset(*rit, "asset", at);
        r.rafters = e;
    }
    return r;
}

// Reads one roof section entry.
RoofSection readRoofSection(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "floor", "x", "y", "settings", "material"});
    RoofSection r;
    r.id = getString(j, "id", where);
    r.floor = getString(j, "floor", where);
    r.x = getNumber(j, "x", where);
    r.y = getNumber(j, "y", where);
    auto sit = j.find("settings");
    if (sit == j.end()) refuse("The field \"settings\" is missing.", child(where, "settings"));
    r.settings = readRoofSettings(*sit, child(where, "settings"));
    r.material = getOptionalString(j, "material", where);
    return r;
}

// Reads one stair core.
StairCore readStairCore(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "outline", "from_floor", "to_floor", "thickness", "material", "door_edge", "door_width", "door_height",
                            "kind", "pit_depth", "overrun", "car", "lift_door_asset", "car_asset"});
    StairCore c;
    c.id = getString(j, "id", where);
    c.outline = readXYList(j, "outline", where, true);
    c.fromFloor = getString(j, "from_floor", where);
    c.toFloor = getString(j, "to_floor", where);
    c.thickness = getNumberOr(j, "thickness", where, c.thickness);
    c.material = getOptionalString(j, "material", where);
    const double edge = getNumberOr(j, "door_edge", where, 0.0);
    if (edge != std::floor(edge) || edge < 0.0 || edge > 100000.0) refuse("The door edge must be a whole number.", child(where, "door_edge"));
    c.doorEdge = static_cast<int>(edge);
    c.doorWidth = getNumberOr(j, "door_width", where, c.doorWidth);
    c.doorHeight = getNumberOr(j, "door_height", where, c.doorHeight);
    if (j.contains("kind")) {
        const auto kind = coreKindFromName(getString(j, "kind", where));
        if (!kind) refuse("The core kind must be \"stair\" or \"lift\".", child(where, "kind"));
        c.kind = *kind;
    }
    c.pitDepth = getNumberOr(j, "pit_depth", where, c.pitDepth);
    c.overrun = getNumberOr(j, "overrun", where, c.overrun);
    c.car = getBoolOr(j, "car", where, true);
    c.liftDoorAsset = readOptionalPartAsset(j, "lift_door_asset", where);
    c.carAsset = readOptionalPartAsset(j, "car_asset", where);
    return c;
}

// Reads one projecting frame.
FacadeFrame readFrame(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "wall", "start", "end", "side", "from_floor", "to_floor", "depth", "thickness", "top", "bottom", "material",
                            "asset"});
    FacadeFrame f;
    f.id = getString(j, "id", where);
    f.wall = getString(j, "wall", where);
    f.start = getNumberOr(j, "start", where, f.start);
    f.end = getNumberOr(j, "end", where, f.end);
    if (const auto name = getOptionalString(j, "side", where)) {
        const auto side = wallSideFromName(*name);
        if (!side) refuse("The side must be \"left\" or \"right\".", child(where, "side"));
        f.side = *side;
    }
    f.fromFloor = getString(j, "from_floor", where);
    f.toFloor = getString(j, "to_floor", where);
    f.depth = getNumberOr(j, "depth", where, f.depth);
    f.thickness = getNumberOr(j, "thickness", where, f.thickness);
    f.top = getBoolOr(j, "top", where, true);
    f.bottom = getBoolOr(j, "bottom", where, true);
    f.material = getOptionalString(j, "material", where);
    f.asset = readOptionalPartAsset(j, "asset", where);
    return f;
}

// Turns roof settings into their JSON form.
Json roofSettingsToJson(const RoofSettings& r)
{
    Json out = Json::object();
    out["type"] = r.type;
    out["pitch"] = r.pitch;
    out["overhang"] = r.overhang;
    out["parapet"] = r.parapet;
    out["direction"] = r.direction ? Json(*r.direction) : Json(nullptr);
    out["second_pitch"] = r.secondPitch;
    out["break_ratio"] = r.breakRatio;
    out["ridge_offset"] = r.ridgeOffset;
    out["rise"] = r.rise;
    if (r.eaveLift != 0.0) {
        out["eave_lift"] = r.eaveLift;
        out["eave_curve"] = r.eaveCurve;
    }
    if (r.covering) {
        Json c = Json::object();
        c["type"] = r.covering->type;
        c["thickness"] = r.covering->thickness;
        c["rounding"] = r.covering->rounding;
        c["material"] = r.covering->material ? Json(*r.covering->material) : Json(nullptr);
        out["covering"] = std::move(c);
    }
    if (r.rafters) {
        Json e = Json::object();
        e["spacing"] = r.rafters->spacing;
        e["width"] = r.rafters->width;
        e["depth"] = r.rafters->depth;
        e["tail"] = r.rafters->tail;
        e["material"] = r.rafters->material ? Json(*r.rafters->material) : Json(nullptr);
        if (r.rafters->asset) e["asset"] = partAssetToJson(*r.rafters->asset);
        out["rafters"] = std::move(e);
    }
    return out;
}

// Reads one deck.
Deck readDeck(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "outline", "top", "thickness", "material", "skirt", "skirt_material"});
    Deck d;
    d.id = getString(j, "id", where);
    d.outline = readXYList(j, "outline", where, true);
    d.top = getNumberOr(j, "top", where, d.top);
    d.thickness = getNumberOr(j, "thickness", where, d.thickness);
    d.material = getOptionalString(j, "material", where);
    d.skirt = getBoolOr(j, "skirt", where, d.skirt);
    d.skirtMaterial = getOptionalString(j, "skirt_material", where);
    return d;
}

// Reads one railing.
Railing readRailing(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "points", "closed", "host", "base", "height", "style", "material", "glass_material", "post_asset",
                            "panel_asset"});
    Railing r;
    r.id = getString(j, "id", where);
    r.points = readXYList(j, "points", where, true);
    r.closed = getBoolOr(j, "closed", where, r.closed);
    r.host = getOptionalString(j, "host", where);
    r.base = getNumberOr(j, "base", where, r.base);
    r.height = getNumberOr(j, "height", where, r.height);
    if (j.contains("style")) r.style = getString(j, "style", where);
    r.material = getOptionalString(j, "material", where);
    r.glassMaterial = getOptionalString(j, "glass_material", where);
    r.postAsset = getOptionalString(j, "post_asset", where);
    r.panelAsset = getOptionalString(j, "panel_asset", where);
    return r;
}

// Reads one canopy.
Canopy readCanopy(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "outline", "height", "thickness", "roof", "material", "underside_material", "fascia_material"});
    Canopy c;
    c.id = getString(j, "id", where);
    c.outline = readXYList(j, "outline", where, true);
    c.height = getNumberOr(j, "height", where, c.height);
    c.thickness = getNumberOr(j, "thickness", where, c.thickness);
    if (auto rit = j.find("roof"); rit != j.end()) c.roof = readRoofSettings(*rit, child(where, "roof"));
    c.material = getOptionalString(j, "material", where);
    c.undersideMaterial = getOptionalString(j, "underside_material", where);
    c.fasciaMaterial = getOptionalString(j, "fascia_material", where);
    return c;
}

// Reads one slat screen.
SlatScreen readSlatScreen(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "wall", "side", "start", "end", "offset", "bottom", "top", "slat_width", "slat_depth", "gap",
                            "direction", "material"});
    SlatScreen s;
    s.id = getString(j, "id", where);
    s.wall = getString(j, "wall", where);
    const auto side = wallSideFromName(getString(j, "side", where));
    if (!side) refuse("The side must be \"left\" or \"right\".", child(where, "side"));
    s.side = *side;
    if (auto it = j.find("start"); it != j.end() && !it->is_null()) s.start = getNumber(j, "start", where);
    if (auto it = j.find("end"); it != j.end() && !it->is_null()) s.end = getNumber(j, "end", where);
    s.offset = getNumberOr(j, "offset", where, s.offset);
    s.bottom = getNumberOr(j, "bottom", where, s.bottom);
    if (auto it = j.find("top"); it != j.end() && !it->is_null()) s.top = getNumber(j, "top", where);
    s.slatWidth = getNumberOr(j, "slat_width", where, s.slatWidth);
    s.slatDepth = getNumberOr(j, "slat_depth", where, s.slatDepth);
    s.gap = getNumberOr(j, "gap", where, s.gap);
    if (j.contains("direction")) s.direction = getString(j, "direction", where);
    s.material = getOptionalString(j, "material", where);
    return s;
}

// Reads one column.
Column readColumn(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "x", "y", "shape", "width", "top_width", "height", "base", "capital", "rotation", "material", "asset"});
    Column c;
    c.id = getString(j, "id", where);
    c.x = getNumber(j, "x", where);
    c.y = getNumber(j, "y", where);
    if (j.contains("shape")) c.shape = getString(j, "shape", where);
    c.width = getNumberOr(j, "width", where, c.width);
    c.topWidth = getOptionalNumber(j, "top_width", where);
    c.height = getOptionalNumber(j, "height", where);
    c.base = getNumberOr(j, "base", where, c.base);
    c.capital = getNumberOr(j, "capital", where, c.capital);
    c.rotation = getNumberOr(j, "rotation", where, c.rotation);
    c.material = getOptionalString(j, "material", where);
    c.asset = readOptionalPartAsset(j, "asset", where);
    return c;
}

// Reads one pergola.
Pergola readPergola(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "outline", "height", "direction", "post_shape", "post_width", "post_spacing", "beam_depth",
                            "beam_width", "rafter_depth", "rafter_width", "rafter_spacing", "slat_spacing", "covering", "material",
                            "post_material", "asset", "post_asset"});
    Pergola p;
    p.id = getString(j, "id", where);
    p.outline = readXYList(j, "outline", where, true);
    p.height = getNumberOr(j, "height", where, p.height);
    p.direction = getOptionalNumber(j, "direction", where);
    if (j.contains("post_shape")) p.postShape = getString(j, "post_shape", where);
    p.postWidth = getNumberOr(j, "post_width", where, p.postWidth);
    p.postSpacing = getNumberOr(j, "post_spacing", where, p.postSpacing);
    p.beamDepth = getNumberOr(j, "beam_depth", where, p.beamDepth);
    p.beamWidth = getNumberOr(j, "beam_width", where, p.beamWidth);
    p.rafterDepth = getNumberOr(j, "rafter_depth", where, p.rafterDepth);
    p.rafterWidth = getNumberOr(j, "rafter_width", where, p.rafterWidth);
    p.rafterSpacing = getNumberOr(j, "rafter_spacing", where, p.rafterSpacing);
    p.slatSpacing = getNumberOr(j, "slat_spacing", where, p.slatSpacing);
    p.covering = getOptionalString(j, "covering", where);
    p.material = getOptionalString(j, "material", where);
    p.postMaterial = getOptionalString(j, "post_material", where);
    p.asset = readOptionalPartAsset(j, "asset", where);
    p.postAsset = readOptionalPartAsset(j, "post_asset", where);
    return p;
}

// Reads one awning.
Awning readAwning(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "wall", "side", "start", "end", "height", "projection", "pitch", "valance", "style", "material",
                            "frame_material", "asset"});
    Awning a;
    a.id = getString(j, "id", where);
    a.wall = getString(j, "wall", where);
    const auto side = wallSideFromName(getString(j, "side", where));
    if (!side) refuse("The side must be \"left\" or \"right\".", child(where, "side"));
    a.side = *side;
    a.start = getOptionalNumber(j, "start", where);
    a.end = getOptionalNumber(j, "end", where);
    a.height = getNumberOr(j, "height", where, a.height);
    a.projection = getNumberOr(j, "projection", where, a.projection);
    a.pitch = getNumberOr(j, "pitch", where, a.pitch);
    a.valance = getNumberOr(j, "valance", where, a.valance);
    if (j.contains("style")) a.style = getString(j, "style", where);
    a.material = getOptionalString(j, "material", where);
    a.frameMaterial = getOptionalString(j, "frame_material", where);
    a.asset = readOptionalPartAsset(j, "asset", where);
    return a;
}

// Reads one band or cornice.
FacadeBand readBand(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "kind", "profile", "height", "profile_height", "profile_depth", "walls", "material", "asset"});
    FacadeBand b;
    b.id = getString(j, "id", where);
    if (j.contains("kind")) {
        const auto kind = bandKindFromName(getString(j, "kind", where));
        if (!kind) refuse("The band kind must be \"band\" or \"cornice\".", child(where, "kind"));
        b.kind = *kind;
    }
    if (j.contains("profile")) b.profile = getString(j, "profile", where);
    b.height = getOptionalNumber(j, "height", where);
    b.profileHeight = getNumberOr(j, "profile_height", where, b.profileHeight);
    b.profileDepth = getNumberOr(j, "profile_depth", where, b.profileDepth);
    if (const Json* walls = getArray(j, "walls", where, false)) {
        for (std::size_t i = 0; i < walls->size(); ++i) {
            if (!(*walls)[i].is_string()) refuse("This value must be text.", child(child(where, "walls"), std::to_string(i)));
            b.walls.push_back((*walls)[i].get<std::string>());
        }
    }
    b.material = getOptionalString(j, "material", where);
    b.asset = readOptionalPartAsset(j, "asset", where);
    return b;
}

// Reads one light well.
LightWell readLightWell(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "outline", "depth", "wall_thickness", "grating", "material", "grating_asset"});
    LightWell w;
    w.id = getString(j, "id", where);
    w.outline = readXYList(j, "outline", where, true);
    w.depth = getOptionalNumber(j, "depth", where);
    w.wallThickness = getNumberOr(j, "wall_thickness", where, w.wallThickness);
    w.grating = getBoolOr(j, "grating", where, false);
    w.material = getOptionalString(j, "material", where);
    w.gratingAsset = readOptionalPartAsset(j, "grating_asset", where);
    return w;
}

// Reads one bay window.
BayWindow readBayWindow(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "wall", "side", "offset", "width", "projection", "shape", "angle", "base", "sill", "height",
                            "to_floor", "roof_type", "roof_pitch", "material", "roof_material", "frame_material", "asset"});
    BayWindow b;
    b.id = getString(j, "id", where);
    b.wall = getString(j, "wall", where);
    b.side = getOptionalSide(j, where);
    b.offset = getNumberOr(j, "offset", where, b.offset);
    b.width = getNumberOr(j, "width", where, b.width);
    b.projection = getNumberOr(j, "projection", where, b.projection);
    if (j.contains("shape")) b.shape = getString(j, "shape", where);
    b.angle = getNumberOr(j, "angle", where, b.angle);
    b.base = getNumberOr(j, "base", where, b.base);
    b.sill = getNumberOr(j, "sill", where, b.sill);
    b.height = getNumberOr(j, "height", where, b.height);
    b.toFloor = getOptionalString(j, "to_floor", where);
    if (j.contains("roof_type")) b.roofType = getString(j, "roof_type", where);
    b.roofPitch = getNumberOr(j, "roof_pitch", where, b.roofPitch);
    b.material = getOptionalString(j, "material", where);
    b.roofMaterial = getOptionalString(j, "roof_material", where);
    b.frameMaterial = getOptionalString(j, "frame_material", where);
    b.asset = readOptionalPartAsset(j, "asset", where);
    return b;
}

// Reads the ruin setting of the plan.
Ruin readRuin(const Json& j, const std::string& where)
{
    expectObject(j, where, {"seed", "amount", "roofs", "glass", "rubble", "rubble_asset"});
    Ruin r;
    if (auto it = j.find("seed"); it != j.end()) {
        if (!it->is_number_integer()) refuse("The seed must be a whole number.", child(where, "seed"));
        const long long seed = it->get<long long>();
        if (seed < -2147483647LL || seed > 2147483647LL) refuse("The seed must be a whole number of at most 2147483647.", child(where, "seed"));
        r.seed = static_cast<int>(seed);
    }
    r.amount = getNumberOr(j, "amount", where, r.amount);
    r.roofs = getBoolOr(j, "roofs", where, true);
    r.glass = getBoolOr(j, "glass", where, true);
    r.rubble = getBoolOr(j, "rubble", where, true);
    r.rubbleAsset = readOptionalPartAsset(j, "rubble_asset", where);
    return r;
}

// Reads one texture placement of a surface.
SurfaceUv readSurfaceUv(const Json& j, const std::string& where)
{
    expectObject(j, where, {"slot", "offset", "rotation", "tile_size"});
    SurfaceUv uv;
    uv.slot = getString(j, "slot", where);
    if (const Json* offset = getArray(j, "offset", where, false)) {
        const std::string at = child(where, "offset");
        if (offset->size() != 2) refuse("The offset must be two numbers, u and v.", at);
        uv.offsetU = numberAt((*offset)[0], at + "/0");
        uv.offsetV = numberAt((*offset)[1], at + "/1");
    }
    uv.rotation = getNumberOr(j, "rotation", where, uv.rotation);
    uv.tileSize = getOptionalNumber(j, "tile_size", where);
    return uv;
}

// Reads one floor void.
FloorVoid readFloorVoid(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "outline", "to_floor", "railing", "railing_style", "railing_height", "railing_material",
                            "glass_material", "post_asset", "panel_asset"});
    FloorVoid v;
    v.id = getString(j, "id", where);
    v.outline = readXYList(j, "outline", where, true);
    v.toFloor = getOptionalString(j, "to_floor", where);
    v.railing = getBoolOr(j, "railing", where, v.railing);
    if (j.contains("railing_style")) v.railingStyle = getString(j, "railing_style", where);
    v.railingHeight = getNumberOr(j, "railing_height", where, v.railingHeight);
    v.railingMaterial = getOptionalString(j, "railing_material", where);
    v.glassMaterial = getOptionalString(j, "glass_material", where);
    v.postAsset = readOptionalPartAsset(j, "post_asset", where);
    v.panelAsset = readOptionalPartAsset(j, "panel_asset", where);
    return v;
}

// Reads one decal.
Decal readDecal(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "decal", "surface", "wall", "side", "x", "y", "z", "width", "height", "rotation", "asset", "style"});
    Decal d;
    d.id = getString(j, "id", where);
    d.decal = getString(j, "decal", where);
    if (j.contains("surface")) {
        const auto surface = decalSurfaceFromName(getString(j, "surface", where));
        if (!surface) refuse("The decal surface must be \"wall\", \"floor\" or \"ceiling\".", child(where, "surface"));
        d.surface = *surface;
    }
    d.wall = getOptionalString(j, "wall", where);
    d.side = getOptionalSide(j, where);
    d.x = getNumber(j, "x", where);
    d.y = getNumber(j, "y", where);
    d.z = getNumberOr(j, "z", where, d.surface == DecalSurface::Wall ? d.z : 0.0);
    d.width = getNumberOr(j, "width", where, d.width);
    d.height = getNumberOr(j, "height", where, d.height);
    d.rotation = getNumberOr(j, "rotation", where, 0.0);
    d.asset = readOptionalPartAsset(j, "asset", where);
    d.style = getOptionalString(j, "style", where);
    return d;
}

// Reads one opening of a shell.
ShellOpening readShellOpening(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "type", "shape", "angle", "width", "height", "sill"});
    ShellOpening o;
    o.id = getString(j, "id", where);
    if (j.contains("type")) {
        const auto type = openingTypeFromName(getString(j, "type", where));
        if (!type) refuse("The opening type must be \"door\", \"window\" or \"plain\".", child(where, "type"));
        o.type = *type;
    }
    if (j.contains("shape")) o.shape = getString(j, "shape", where);
    o.angle = getNumberOr(j, "angle", where, 0.0);
    o.width = getNumberOr(j, "width", where, o.width);
    o.height = getNumberOr(j, "height", where, o.height);
    o.sill = getNumberOr(j, "sill", where, 0.0);
    return o;
}

// Reads one shell.
Shell readShell(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "type", "outline", "rise", "thickness", "material", "openings"});
    Shell s;
    s.id = getString(j, "id", where);
    if (j.contains("type")) s.type = getString(j, "type", where);
    s.outline = readXYList(j, "outline", where, true);
    s.rise = getNumberOr(j, "rise", where, s.rise);
    s.thickness = getNumberOr(j, "thickness", where, s.thickness);
    s.material = getOptionalString(j, "material", where);
    s.openings = readList<ShellOpening>(j, "openings", where, readShellOpening);
    return s;
}

// Reads one set of ceiling fixtures.
FixtureSet readFixtureSet(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "room", "kind", "layout", "spacing", "count", "edge_offset", "at", "rotation", "power",
                            "material", "asset"});
    FixtureSet f;
    f.id = getString(j, "id", where);
    f.room = getString(j, "room", where);
    if (j.contains("kind")) f.kind = getString(j, "kind", where);
    if (j.contains("layout")) f.layout = getString(j, "layout", where);
    f.spacing = getNumberOr(j, "spacing", where, f.spacing);
    if (auto it = j.find("count"); it != j.end()) {
        if (!it->is_number_integer()) refuse("The count must be a whole number.", child(where, "count"));
        const long long count = it->get<long long>();
        if (count < 0 || count > 10000) refuse("The count must be a whole number from 0 to 10000.", child(where, "count"));
        f.count = static_cast<int>(count);
    }
    f.edgeOffset = getNumberOr(j, "edge_offset", where, f.edgeOffset);
    if (auto it = j.find("at"); it != j.end() && !it->is_null()) f.at = readXY(*it, child(where, "at"));
    f.rotation = getNumberOr(j, "rotation", where, f.rotation);
    f.power = getOptionalNumber(j, "power", where);
    f.material = getOptionalString(j, "material", where);
    f.asset = readOptionalPartAsset(j, "asset", where);
    return f;
}

// Reads one flat.
Flat readFlat(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "name", "rooms", "front_door"});
    Flat f;
    f.id = getString(j, "id", where);
    f.name = getString(j, "name", where);
    const Json* rooms = getArray(j, "rooms", where, true);
    for (std::size_t i = 0; i < rooms->size(); ++i) {
        const std::string at = child(child(where, "rooms"), std::to_string(i));
        if (!(*rooms)[i].is_string()) refuse("This value must be text.", at);
        f.rooms.push_back((*rooms)[i].get<std::string>());
    }
    f.frontDoor = getOptionalString(j, "front_door", where);
    return f;
}

// Reads one dormer.
Dormer readDormer(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "x", "y", "type", "width", "depth", "pitch", "window_width", "window_height", "window_sill",
                            "material", "roof_material"});
    Dormer d;
    d.id = getString(j, "id", where);
    d.x = getNumber(j, "x", where);
    d.y = getNumber(j, "y", where);
    if (j.contains("type")) d.type = getString(j, "type", where);
    d.width = getNumberOr(j, "width", where, d.width);
    d.depth = getNumberOr(j, "depth", where, d.depth);
    d.pitch = getNumberOr(j, "pitch", where, d.pitch);
    d.windowWidth = getNumberOr(j, "window_width", where, d.windowWidth);
    d.windowHeight = getNumberOr(j, "window_height", where, d.windowHeight);
    d.windowSill = getNumberOr(j, "window_sill", where, d.windowSill);
    d.material = getOptionalString(j, "material", where);
    d.roofMaterial = getOptionalString(j, "roof_material", where);
    return d;
}

// Reads one light strip.
LightStrip readLightStrip(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "kind", "points", "z", "stair", "power"});
    LightStrip l;
    l.id = getString(j, "id", where);
    const auto kind = lightStripKindFromName(getString(j, "kind", where));
    if (!kind) refuse("The light strip kind must be \"cove\", \"soffit\", \"edge\" or \"step\".", child(where, "kind"));
    l.kind = *kind;
    l.points = readXYList(j, "points", where, false);
    l.z = getNumberOr(j, "z", where, l.z);
    l.stair = getOptionalString(j, "stair", where);
    l.power = getNumberOr(j, "power", where, l.power);
    return l;
}

// Reads one gate of a site boundary.
Gate readGate(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "offset", "width", "sliding", "material"});
    Gate g;
    g.id = getString(j, "id", where);
    g.offset = getNumber(j, "offset", where);
    g.width = getNumberOr(j, "width", where, g.width);
    g.sliding = getBoolOr(j, "sliding", where, g.sliding);
    g.material = getOptionalString(j, "material", where);
    return g;
}

// Reads one fence or boundary wall.
SiteBoundary readBoundary(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "kind", "points", "closed", "height", "thickness", "style", "material", "gates"});
    SiteBoundary b;
    b.id = getString(j, "id", where);
    if (j.contains("kind")) {
        const auto kind = boundaryKindFromName(getString(j, "kind", where));
        if (!kind) refuse("The boundary kind must be \"fence\" or \"wall\".", child(where, "kind"));
        b.kind = *kind;
    }
    b.points = readXYList(j, "points", where, true);
    b.closed = getBoolOr(j, "closed", where, b.closed);
    b.height = getNumberOr(j, "height", where, b.height);
    b.thickness = getNumberOr(j, "thickness", where, b.thickness);
    if (j.contains("style")) b.style = getString(j, "style", where);
    b.material = getOptionalString(j, "material", where);
    b.gates = readList<Gate>(j, "gates", where, readGate);
    return b;
}

// Reads one flat site surface.
SiteSurface readSiteSurface(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "kind", "outline", "thickness", "material"});
    SiteSurface s;
    s.id = getString(j, "id", where);
    if (j.contains("kind")) {
        const auto kind = siteSurfaceKindFromName(getString(j, "kind", where));
        if (!kind) refuse("The surface kind must be \"path\", \"driveway\", \"paving\" or \"lawn\".", child(where, "kind"));
        s.kind = *kind;
    }
    s.outline = readXYList(j, "outline", where, true);
    s.thickness = getNumberOr(j, "thickness", where, s.thickness);
    s.material = getOptionalString(j, "material", where);
    return s;
}

// Reads everything round the building.
Site readSite(const Json& j, const std::string& where)
{
    expectObject(j, where, {"ground", "boundaries", "surfaces"});
    Site site;
    if (auto git = j.find("ground"); git != j.end()) {
        const std::string at = child(where, "ground");
        expectObject(*git, at, {"enabled", "margin", "material"});
        site.ground.enabled = getBoolOr(*git, "enabled", at, site.ground.enabled);
        site.ground.margin = getNumberOr(*git, "margin", at, site.ground.margin);
        site.ground.material = getOptionalString(*git, "material", at);
    }
    site.boundaries = readList<SiteBoundary>(j, "boundaries", where, readBoundary);
    site.surfaces = readList<SiteSurface>(j, "surfaces", where, readSiteSurface);
    return site;
}

// Reads the foundation band.
Foundation readFoundation(const Json& j, const std::string& where)
{
    expectObject(j, where, {"enabled", "height", "step_out", "material"});
    Foundation f;
    f.enabled = getBoolOr(j, "enabled", where, f.enabled);
    f.height = getNumberOr(j, "height", where, f.height);
    f.stepOut = getNumberOr(j, "step_out", where, f.stepOut);
    f.material = getOptionalString(j, "material", where);
    return f;
}

// Writes text that may be empty, as null when it is.
Json optionalText(const std::optional<std::string>& v)
{
    return v ? Json(*v) : Json(nullptr);
}

// Writes a number that may be empty, as null when it is.
Json optionalNumber(const std::optional<double>& v)
{
    return v ? Json(*v) : Json(nullptr);
}

// Writes a list of positions.
Json xyListToJson(const std::vector<PlanXY>& points)
{
    Json out = Json::array();
    for (const PlanXY& p : points) {
        Json jp = Json::object();
        jp["x"] = p.x;
        jp["y"] = p.y;
        out.push_back(std::move(jp));
    }
    return out;
}

// Writes the cladding zones of a wall.
Json claddingToJson(const std::vector<CladdingZone>& zones)
{
    Json out = Json::array();
    for (const CladdingZone& c : zones) {
        Json jc = Json::object();
        jc["id"] = c.id;
        jc["side"] = std::string(wallSideName(c.side));
        jc["start"] = c.start;
        jc["end"] = c.end;
        jc["bottom"] = c.bottom;
        jc["top"] = c.top;
        jc["depth"] = c.depth;
        jc["material"] = c.material;
        out.push_back(std::move(jc));
    }
    return out;
}

// Writes the decks of a floor.
Json decksToJson(const std::vector<Deck>& decks)
{
    Json out = Json::array();
    for (const Deck& d : decks) {
        Json jd = Json::object();
        jd["id"] = d.id;
        jd["outline"] = xyListToJson(d.outline);
        jd["top"] = d.top;
        jd["thickness"] = d.thickness;
        jd["material"] = optionalText(d.material);
        jd["skirt"] = d.skirt;
        jd["skirt_material"] = optionalText(d.skirtMaterial);
        out.push_back(std::move(jd));
    }
    return out;
}

// Writes the railings of a floor.
Json railingsToJson(const std::vector<Railing>& railings)
{
    Json out = Json::array();
    for (const Railing& r : railings) {
        Json jr = Json::object();
        jr["id"] = r.id;
        jr["points"] = xyListToJson(r.points);
        jr["closed"] = r.closed;
        jr["host"] = optionalText(r.host);
        jr["base"] = r.base;
        jr["height"] = r.height;
        jr["style"] = r.style;
        jr["material"] = optionalText(r.material);
        jr["glass_material"] = optionalText(r.glassMaterial);
        jr["post_asset"] = optionalText(r.postAsset);
        jr["panel_asset"] = optionalText(r.panelAsset);
        out.push_back(std::move(jr));
    }
    return out;
}

// Writes the canopies of a floor.
Json canopiesToJson(const std::vector<Canopy>& canopies)
{
    Json out = Json::array();
    for (const Canopy& c : canopies) {
        Json jc = Json::object();
        jc["id"] = c.id;
        jc["outline"] = xyListToJson(c.outline);
        jc["height"] = c.height;
        jc["thickness"] = c.thickness;
        jc["roof"] = roofSettingsToJson(c.roof);
        jc["material"] = optionalText(c.material);
        jc["underside_material"] = optionalText(c.undersideMaterial);
        jc["fascia_material"] = optionalText(c.fasciaMaterial);
        out.push_back(std::move(jc));
    }
    return out;
}

// Turns the frames into their JSON form.
Json framesToJson(const std::vector<FacadeFrame>& frames)
{
    Json out = Json::array();
    for (const FacadeFrame& f : frames) {
        Json jf = Json::object();
        jf["id"] = f.id;
        jf["wall"] = f.wall;
        jf["start"] = f.start;
        jf["end"] = f.end;
        jf["side"] = f.side ? Json(std::string(wallSideName(*f.side))) : Json(nullptr);
        jf["from_floor"] = f.fromFloor;
        jf["to_floor"] = f.toFloor;
        jf["depth"] = f.depth;
        jf["thickness"] = f.thickness;
        jf["top"] = f.top;
        jf["bottom"] = f.bottom;
        jf["material"] = optionalText(f.material);
        if (f.asset) jf["asset"] = partAssetToJson(*f.asset);
        out.push_back(std::move(jf));
    }
    return out;
}

// Turns the stair cores into their JSON form.
Json stairCoresToJson(const std::vector<StairCore>& cores)
{
    Json out = Json::array();
    for (const StairCore& c : cores) {
        Json jc = Json::object();
        jc["id"] = c.id;
        jc["outline"] = xyListToJson(c.outline);
        jc["from_floor"] = c.fromFloor;
        jc["to_floor"] = c.toFloor;
        jc["thickness"] = c.thickness;
        jc["material"] = optionalText(c.material);
        jc["door_edge"] = c.doorEdge;
        jc["door_width"] = c.doorWidth;
        jc["door_height"] = c.doorHeight;
        if (c.kind == CoreKind::Lift) {
            jc["kind"] = std::string(coreKindName(c.kind));
            jc["pit_depth"] = c.pitDepth;
            jc["overrun"] = c.overrun;
            jc["car"] = c.car;
        }
        if (c.liftDoorAsset) jc["lift_door_asset"] = partAssetToJson(*c.liftDoorAsset);
        if (c.carAsset) jc["car_asset"] = partAssetToJson(*c.carAsset);
        out.push_back(std::move(jc));
    }
    return out;
}

// Writes the slat screens of a floor.
Json slatScreensToJson(const std::vector<SlatScreen>& screens)
{
    Json out = Json::array();
    for (const SlatScreen& s : screens) {
        Json js = Json::object();
        js["id"] = s.id;
        js["wall"] = s.wall;
        js["side"] = std::string(wallSideName(s.side));
        js["start"] = s.start ? Json(*s.start) : Json(nullptr);
        js["end"] = s.end ? Json(*s.end) : Json(nullptr);
        js["offset"] = s.offset;
        js["bottom"] = s.bottom;
        js["top"] = s.top ? Json(*s.top) : Json(nullptr);
        js["slat_width"] = s.slatWidth;
        js["slat_depth"] = s.slatDepth;
        js["gap"] = s.gap;
        js["direction"] = s.direction;
        js["material"] = optionalText(s.material);
        out.push_back(std::move(js));
    }
    return out;
}

// Writes the columns of a floor.
Json columnsToJson(const std::vector<Column>& columns)
{
    Json out = Json::array();
    for (const Column& c : columns) {
        Json jc = Json::object();
        jc["id"] = c.id;
        jc["x"] = c.x;
        jc["y"] = c.y;
        jc["shape"] = c.shape;
        jc["width"] = c.width;
        jc["top_width"] = optionalNumber(c.topWidth);
        jc["height"] = optionalNumber(c.height);
        jc["base"] = c.base;
        jc["capital"] = c.capital;
        jc["rotation"] = c.rotation;
        jc["material"] = optionalText(c.material);
        if (c.asset) jc["asset"] = partAssetToJson(*c.asset);
        out.push_back(std::move(jc));
    }
    return out;
}

// Writes the pergolas of a floor.
Json pergolasToJson(const std::vector<Pergola>& pergolas)
{
    Json out = Json::array();
    for (const Pergola& p : pergolas) {
        Json jp = Json::object();
        jp["id"] = p.id;
        jp["outline"] = xyListToJson(p.outline);
        jp["height"] = p.height;
        jp["direction"] = optionalNumber(p.direction);
        jp["post_shape"] = p.postShape;
        jp["post_width"] = p.postWidth;
        jp["post_spacing"] = p.postSpacing;
        jp["beam_depth"] = p.beamDepth;
        jp["beam_width"] = p.beamWidth;
        jp["rafter_depth"] = p.rafterDepth;
        jp["rafter_width"] = p.rafterWidth;
        jp["rafter_spacing"] = p.rafterSpacing;
        jp["slat_spacing"] = p.slatSpacing;
        if (p.covering) jp["covering"] = *p.covering;
        jp["material"] = optionalText(p.material);
        jp["post_material"] = optionalText(p.postMaterial);
        if (p.asset) jp["asset"] = partAssetToJson(*p.asset);
        if (p.postAsset) jp["post_asset"] = partAssetToJson(*p.postAsset);
        out.push_back(std::move(jp));
    }
    return out;
}

// Writes the awnings of a floor.
Json awningsToJson(const std::vector<Awning>& awnings)
{
    Json out = Json::array();
    for (const Awning& a : awnings) {
        Json ja = Json::object();
        ja["id"] = a.id;
        ja["wall"] = a.wall;
        ja["side"] = std::string(wallSideName(a.side));
        ja["start"] = optionalNumber(a.start);
        ja["end"] = optionalNumber(a.end);
        ja["height"] = a.height;
        ja["projection"] = a.projection;
        ja["pitch"] = a.pitch;
        ja["valance"] = a.valance;
        ja["style"] = a.style;
        ja["material"] = optionalText(a.material);
        ja["frame_material"] = optionalText(a.frameMaterial);
        if (a.asset) ja["asset"] = partAssetToJson(*a.asset);
        out.push_back(std::move(ja));
    }
    return out;
}

// Writes the bands and cornices of a floor.
Json bandsToJson(const std::vector<FacadeBand>& bands)
{
    Json out = Json::array();
    for (const FacadeBand& b : bands) {
        Json jb = Json::object();
        jb["id"] = b.id;
        jb["kind"] = std::string(bandKindName(b.kind));
        jb["profile"] = b.profile;
        jb["height"] = optionalNumber(b.height);
        jb["profile_height"] = b.profileHeight;
        jb["profile_depth"] = b.profileDepth;
        Json walls = Json::array();
        for (const Id& w : b.walls) walls.push_back(w);
        jb["walls"] = std::move(walls);
        jb["material"] = optionalText(b.material);
        if (b.asset) jb["asset"] = partAssetToJson(*b.asset);
        out.push_back(std::move(jb));
    }
    return out;
}

// Writes the light wells of a floor.
Json lightWellsToJson(const std::vector<LightWell>& wells)
{
    Json out = Json::array();
    for (const LightWell& w : wells) {
        Json jw = Json::object();
        jw["id"] = w.id;
        jw["outline"] = xyListToJson(w.outline);
        jw["depth"] = optionalNumber(w.depth);
        jw["wall_thickness"] = w.wallThickness;
        jw["grating"] = w.grating;
        jw["material"] = optionalText(w.material);
        if (w.gratingAsset) jw["grating_asset"] = partAssetToJson(*w.gratingAsset);
        out.push_back(std::move(jw));
    }
    return out;
}

// Writes the bay windows of a floor.
Json bayWindowsToJson(const std::vector<BayWindow>& bays)
{
    Json out = Json::array();
    for (const BayWindow& b : bays) {
        Json jb = Json::object();
        jb["id"] = b.id;
        jb["wall"] = b.wall;
        jb["side"] = b.side ? Json(std::string(wallSideName(*b.side))) : Json(nullptr);
        jb["offset"] = b.offset;
        jb["width"] = b.width;
        jb["projection"] = b.projection;
        jb["shape"] = b.shape;
        jb["angle"] = b.angle;
        jb["base"] = b.base;
        jb["sill"] = b.sill;
        jb["height"] = b.height;
        jb["to_floor"] = optionalText(b.toFloor);
        jb["roof_type"] = b.roofType;
        jb["roof_pitch"] = b.roofPitch;
        jb["material"] = optionalText(b.material);
        jb["roof_material"] = optionalText(b.roofMaterial);
        jb["frame_material"] = optionalText(b.frameMaterial);
        if (b.asset) jb["asset"] = partAssetToJson(*b.asset);
        out.push_back(std::move(jb));
    }
    return out;
}

// Writes the grid of a curtain wall.
Json curtainToJson(const CurtainGrid& g)
{
    Json jc = Json::object();
    jc["mullion_spacing"] = g.mullionSpacing;
    jc["transom_spacing"] = g.transomSpacing;
    jc["mullion_width"] = g.mullionWidth;
    jc["mullion_depth"] = g.mullionDepth;
    jc["frame_material"] = optionalText(g.frameMaterial);
    jc["glass_material"] = optionalText(g.glassMaterial);
    if (g.mullionAsset) jc["mullion_asset"] = partAssetToJson(*g.mullionAsset);
    if (g.panelAsset) jc["panel_asset"] = partAssetToJson(*g.panelAsset);
    return jc;
}

// Writes the half-timber framing of a wall.
Json halfTimberToJson(const HalfTimber& t)
{
    Json jt = Json::object();
    jt["side"] = t.side ? Json(std::string(wallSideName(*t.side))) : Json(nullptr);
    jt["pattern"] = t.pattern;
    jt["spacing"] = t.spacing;
    jt["member_width"] = t.memberWidth;
    jt["depth"] = t.depth;
    jt["bottom"] = t.bottom;
    jt["top"] = optionalNumber(t.top);
    jt["material"] = optionalText(t.material);
    if (t.asset) jt["asset"] = partAssetToJson(*t.asset);
    return jt;
}

// Writes the log settings of a log wall.
Json logWallToJson(const LogWall& l)
{
    Json jl = Json::object();
    jl["profile"] = l.profile;
    jl["size"] = l.size;
    jl["overhang"] = l.overhang;
    jl["notch"] = l.notch;
    jl["material"] = optionalText(l.material);
    if (l.cornerAsset) jl["corner_asset"] = partAssetToJson(*l.cornerAsset);
    return jl;
}

// Writes the false ceiling of a room.
Json falseCeilingToJson(const FalseCeiling& c)
{
    Json jc = Json::object();
    jc["style"] = c.style;
    jc["drop"] = c.drop;
    jc["border"] = c.border;
    jc["step"] = c.step;
    jc["cove_light"] = c.coveLight;
    jc["coffer_size"] = c.cofferSize;
    jc["material"] = optionalText(c.material);
    if (c.asset) jc["asset"] = partAssetToJson(*c.asset);
    return jc;
}

// Writes the floor voids of a floor.
Json floorVoidsToJson(const std::vector<FloorVoid>& voids)
{
    Json out = Json::array();
    for (const FloorVoid& v : voids) {
        Json jv = Json::object();
        jv["id"] = v.id;
        jv["outline"] = xyListToJson(v.outline);
        jv["to_floor"] = optionalText(v.toFloor);
        jv["railing"] = v.railing;
        jv["railing_style"] = v.railingStyle;
        jv["railing_height"] = v.railingHeight;
        jv["railing_material"] = optionalText(v.railingMaterial);
        jv["glass_material"] = optionalText(v.glassMaterial);
        if (v.postAsset) jv["post_asset"] = partAssetToJson(*v.postAsset);
        if (v.panelAsset) jv["panel_asset"] = partAssetToJson(*v.panelAsset);
        out.push_back(std::move(jv));
    }
    return out;
}

// Writes the decals of a floor.
Json decalsToJson(const std::vector<Decal>& decals)
{
    Json out = Json::array();
    for (const Decal& d : decals) {
        Json jd = Json::object();
        jd["id"] = d.id;
        jd["decal"] = d.decal;
        jd["surface"] = std::string(decalSurfaceName(d.surface));
        if (d.wall) jd["wall"] = *d.wall;
        if (d.side) jd["side"] = std::string(wallSideName(*d.side));
        jd["x"] = d.x;
        jd["y"] = d.y;
        jd["z"] = d.z;
        jd["width"] = d.width;
        jd["height"] = d.height;
        jd["rotation"] = d.rotation;
        if (d.asset) jd["asset"] = partAssetToJson(*d.asset);
        if (d.style) jd["style"] = *d.style;
        out.push_back(std::move(jd));
    }
    return out;
}

// Writes the shells of a floor.
Json shellsToJson(const std::vector<Shell>& shells)
{
    Json out = Json::array();
    for (const Shell& s : shells) {
        Json js = Json::object();
        js["id"] = s.id;
        js["type"] = s.type;
        js["outline"] = xyListToJson(s.outline);
        js["rise"] = s.rise;
        js["thickness"] = s.thickness;
        js["material"] = optionalText(s.material);
        Json openings = Json::array();
        for (const ShellOpening& o : s.openings) {
            Json jo = Json::object();
            jo["id"] = o.id;
            jo["type"] = std::string(openingTypeName(o.type));
            jo["shape"] = o.shape;
            jo["angle"] = o.angle;
            jo["width"] = o.width;
            jo["height"] = o.height;
            jo["sill"] = o.sill;
            openings.push_back(std::move(jo));
        }
        js["openings"] = std::move(openings);
        out.push_back(std::move(js));
    }
    return out;
}

// Writes the jali pattern of an opening.
Json jaliToJson(const JaliFill& f)
{
    Json jj = Json::object();
    jj["pattern"] = f.pattern;
    jj["image"] = optionalText(f.image);
    jj["thickness"] = f.thickness;
    jj["depth"] = f.depth;
    if (f.asset) jj["asset"] = partAssetToJson(*f.asset);
    return jj;
}

// Writes the ceiling fixture sets of a floor.
Json fixtureSetsToJson(const std::vector<FixtureSet>& sets)
{
    Json out = Json::array();
    for (const FixtureSet& f : sets) {
        Json jf = Json::object();
        jf["id"] = f.id;
        jf["room"] = f.room;
        jf["kind"] = f.kind;
        jf["layout"] = f.layout;
        jf["spacing"] = f.spacing;
        jf["count"] = f.count;
        jf["edge_offset"] = f.edgeOffset;
        if (f.at) {
            Json at = Json::object();
            at["x"] = f.at->x;
            at["y"] = f.at->y;
            jf["at"] = std::move(at);
        } else {
            jf["at"] = nullptr;
        }
        jf["rotation"] = f.rotation;
        jf["power"] = optionalNumber(f.power);
        jf["material"] = optionalText(f.material);
        if (f.asset) jf["asset"] = partAssetToJson(*f.asset);
        out.push_back(std::move(jf));
    }
    return out;
}

// Writes the ruin setting of the plan.
Json ruinToJson(const Ruin& r)
{
    Json jr = Json::object();
    jr["seed"] = r.seed;
    jr["amount"] = r.amount;
    jr["roofs"] = r.roofs;
    jr["glass"] = r.glass;
    jr["rubble"] = r.rubble;
    if (r.rubbleAsset) jr["rubble_asset"] = partAssetToJson(*r.rubbleAsset);
    return jr;
}

// Writes the texture placements of the plan.
Json surfaceUvsToJson(const std::vector<SurfaceUv>& list)
{
    Json out = Json::array();
    for (const SurfaceUv& uv : list) {
        Json ju = Json::object();
        ju["slot"] = uv.slot;
        ju["offset"] = Json::array({uv.offsetU, uv.offsetV});
        ju["rotation"] = uv.rotation;
        ju["tile_size"] = optionalNumber(uv.tileSize);
        out.push_back(std::move(ju));
    }
    return out;
}

// Writes the surround of an opening.
Json surroundToJson(const OpeningSurround& s)
{
    Json js = Json::object();
    js["depth"] = s.depth;
    js["width"] = s.width;
    js["side"] = s.side ? Json(std::string(wallSideName(*s.side))) : Json(nullptr);
    js["profile"] = optionalText(s.profile);
    js["bottom"] = s.bottom;
    js["material"] = optionalText(s.material);
    if (s.asset) js["asset"] = partAssetToJson(*s.asset);
    return js;
}

// Writes the flats of a floor.
Json flatsToJson(const std::vector<Flat>& flats)
{
    Json out = Json::array();
    for (const Flat& f : flats) {
        Json jf = Json::object();
        jf["id"] = f.id;
        jf["name"] = f.name;
        Json rooms = Json::array();
        for (const Id& room : f.rooms) rooms.push_back(room);
        jf["rooms"] = std::move(rooms);
        jf["front_door"] = optionalText(f.frontDoor);
        out.push_back(std::move(jf));
    }
    return out;
}

// Writes the dormers of a floor.
Json dormersToJson(const std::vector<Dormer>& dormers)
{
    Json out = Json::array();
    for (const Dormer& d : dormers) {
        Json jd = Json::object();
        jd["id"] = d.id;
        jd["x"] = d.x;
        jd["y"] = d.y;
        jd["type"] = d.type;
        jd["width"] = d.width;
        jd["depth"] = d.depth;
        jd["pitch"] = d.pitch;
        jd["window_width"] = d.windowWidth;
        jd["window_height"] = d.windowHeight;
        jd["window_sill"] = d.windowSill;
        jd["material"] = optionalText(d.material);
        jd["roof_material"] = optionalText(d.roofMaterial);
        out.push_back(std::move(jd));
    }
    return out;
}

// Writes the light strips of a floor.
Json lightStripsToJson(const std::vector<LightStrip>& strips)
{
    Json out = Json::array();
    for (const LightStrip& l : strips) {
        Json jl = Json::object();
        jl["id"] = l.id;
        jl["kind"] = std::string(lightStripKindName(l.kind));
        jl["points"] = xyListToJson(l.points);
        jl["z"] = l.z;
        jl["stair"] = optionalText(l.stair);
        jl["power"] = l.power;
        out.push_back(std::move(jl));
    }
    return out;
}

// Writes everything round the building.
Json siteToJson(const Site& site)
{
    Json out = Json::object();
    Json ground = Json::object();
    ground["enabled"] = site.ground.enabled;
    ground["margin"] = site.ground.margin;
    ground["material"] = optionalText(site.ground.material);
    out["ground"] = std::move(ground);
    Json boundaries = Json::array();
    for (const SiteBoundary& b : site.boundaries) {
        Json jb = Json::object();
        jb["id"] = b.id;
        jb["kind"] = std::string(boundaryKindName(b.kind));
        jb["points"] = xyListToJson(b.points);
        jb["closed"] = b.closed;
        jb["height"] = b.height;
        jb["thickness"] = b.thickness;
        jb["style"] = b.style;
        jb["material"] = optionalText(b.material);
        Json gates = Json::array();
        for (const Gate& g : b.gates) {
            Json jg = Json::object();
            jg["id"] = g.id;
            jg["offset"] = g.offset;
            jg["width"] = g.width;
            jg["sliding"] = g.sliding;
            jg["material"] = optionalText(g.material);
            gates.push_back(std::move(jg));
        }
        jb["gates"] = std::move(gates);
        boundaries.push_back(std::move(jb));
    }
    out["boundaries"] = std::move(boundaries);
    Json surfaces = Json::array();
    for (const SiteSurface& s : site.surfaces) {
        Json js = Json::object();
        js["id"] = s.id;
        js["kind"] = std::string(siteSurfaceKindName(s.kind));
        js["outline"] = xyListToJson(s.outline);
        js["thickness"] = s.thickness;
        js["material"] = optionalText(s.material);
        surfaces.push_back(std::move(js));
    }
    out["surfaces"] = std::move(surfaces);
    return out;
}

// Writes the foundation band.
Json foundationToJson(const Foundation& f)
{
    Json out = Json::object();
    out["enabled"] = f.enabled;
    out["height"] = f.height;
    out["step_out"] = f.stepOut;
    out["material"] = optionalText(f.material);
    return out;
}

// Reads one floor.
Floor readFloor(const Json& j, const std::string& where)
{
    expectObject(j, where, {"id", "name", "image", "ceiling_height", "points", "walls", "rooms", "openings", "items",
                         "slab_thickness", "image_offset", "stairs", "lights", "decks", "railings", "canopies", "dormers",
                         "light_strips", "slat_screens", "flats", "columns", "pergolas", "awnings", "bands", "light_wells", "bay_windows",
                         "voids", "ceiling_fixtures", "decals", "shells", "steps_at_doors"});
    Floor f;
    f.id = getString(j, "id", where);
    f.name = j.contains("name") ? getString(j, "name", where) : f.id;
    f.image = getOptionalString(j, "image", where);
    f.ceilingHeight = getNumberOr(j, "ceiling_height", where, kDefaultCeilingHeight);
    f.points = readList<Point>(j, "points", where, readPoint);
    f.walls = readList<Wall>(j, "walls", where, readWall);
    f.rooms = readList<Room>(j, "rooms", where, readRoom);
    f.openings = readList<Opening>(j, "openings", where, readOpening);
    f.items = readList<Item>(j, "items", where, readItem);
    f.slabThickness = getNumberOr(j, "slab_thickness", where, kDefaultSlabThickness);
    if (auto oit = j.find("image_offset"); oit != j.end()) {
        const std::string at = child(where, "image_offset");
        expectObject(*oit, at, {"x", "y"});
        f.imageOffset.x = getNumber(*oit, "x", at);
        f.imageOffset.y = getNumber(*oit, "y", at);
    }
    f.stairs = readList<Stair>(j, "stairs", where, readStair);
    f.lights = readList<LightMarker>(j, "lights", where, readLight);
    f.decks = readList<Deck>(j, "decks", where, readDeck);
    f.railings = readList<Railing>(j, "railings", where, readRailing);
    f.canopies = readList<Canopy>(j, "canopies", where, readCanopy);
    f.dormers = readList<Dormer>(j, "dormers", where, readDormer);
    f.lightStrips = readList<LightStrip>(j, "light_strips", where, readLightStrip);
    f.slatScreens = readList<SlatScreen>(j, "slat_screens", where, readSlatScreen);
    f.flats = readList<Flat>(j, "flats", where, readFlat);
    f.columns = readList<Column>(j, "columns", where, readColumn);
    f.pergolas = readList<Pergola>(j, "pergolas", where, readPergola);
    f.awnings = readList<Awning>(j, "awnings", where, readAwning);
    f.bands = readList<FacadeBand>(j, "bands", where, readBand);
    f.lightWells = readList<LightWell>(j, "light_wells", where, readLightWell);
    f.bayWindows = readList<BayWindow>(j, "bay_windows", where, readBayWindow);
    f.voids = readList<FloorVoid>(j, "voids", where, readFloorVoid);
    f.fixtures = readList<FixtureSet>(j, "ceiling_fixtures", where, readFixtureSet);
    f.decals = readList<Decal>(j, "decals", where, readDecal);
    f.shells = readList<Shell>(j, "shells", where, readShell);
    f.stepsAtDoors = getBoolOr(j, "steps_at_doors", where, true);
    return f;
}

// Checks "format" and upgrades the JSON to the current version. found gets the version in the file, even when the upgrade fails.
void prepare(Json& json, std::string_view format, int currentVersion, std::span<const Migration> steps, int& found,
             bool& migrated)
{
    if (!json.is_object()) refuse("The file must hold one JSON object.", "");
    auto fit = json.find("format");
    if (fit == json.end()) refuse("The field \"format\" is missing.", "/format");
    if (!fit->is_string() || fit->get<std::string>() != format) {
        refuse("This is not a " + std::string(format) + " file.", "/format");
    }
    found = 0;
    auto vit = json.find("version");
    if (vit != json.end() && vit->is_number_integer()) found = vit->get<int>();

    if (auto s = migrateJson(json, currentVersion, steps); !s.ok()) {
        if (s.code == ErrorCode::UnsupportedVersion) {
            const std::string_view file = format == kPlanFormatName ? kPlanFileName : kProjectFileName;
            s.message = newerFileMessage(file, json.at("version").get<long long>());
        }
        throw ReadError{s};
    }
    migrated = found != currentVersion;
}

// Writes the generator of an item, parameters sorted by id.
Json generatorUseToJson(const GeneratorUse& g)
{
    Json out = Json::object();
    out["name"] = g.name;
    std::vector<const GeneratorParamValue*> sorted;
    for (const auto& p : g.params) sorted.push_back(&p);
    std::sort(sorted.begin(), sorted.end(), [](const auto* a, const auto* b) { return a->id < b->id; });
    Json params = Json::object();
    for (const auto* p : sorted) {
        if (const double* d = std::get_if<double>(&p->value)) params[p->id] = *d;
        else if (const bool* b = std::get_if<bool>(&p->value)) params[p->id] = *b;
        else {
            const std::string& text = std::get<std::string>(p->value);
            params[p->id] = text.empty() ? Json(nullptr) : Json(text);
        }
    }
    out["params"] = std::move(params);
    return out;
}

}

namespace {

// The keys of the details' asset list, in the order they are written.
constexpr std::string_view kDetailAssetRoles[] = {"skirting", "cornice", "casing", "sill", "coping", "slab_edge"};

// Turns the plan's architectural details into their plan.json form.
Json detailsToJson(const PlanDetails& d)
{
    Json out = Json::object();
    Json coping = Json::object();
    coping["enabled"] = d.coping.enabled;
    coping["thickness"] = d.coping.thickness;
    coping["overhang"] = d.coping.overhang;
    coping["material"] = optionalText(d.coping.material);
    out["coping"] = std::move(coping);
    Json edge = Json::object();
    edge["enabled"] = d.slabEdge.enabled;
    edge["profile"] = d.slabEdge.profile;
    edge["height"] = d.slabEdge.height;
    edge["depth"] = d.slabEdge.depth;
    edge["material"] = optionalText(d.slabEdge.material);
    out["slab_edge"] = std::move(edge);
    Json assets = Json::object();
    for (std::string_view role : kDetailAssetRoles) {
        const std::optional<PartAsset>* asset = detailAssetField(d, role);
        assets[std::string(role)] = asset && *asset ? partAssetToJson(**asset) : Json(nullptr);
    }
    out["assets"] = std::move(assets);
    Json rooms = Json::array();
    for (const RoomTypeTrim& entry : d.roomTypes) {
        Json je = Json::object();
        je["room_type"] = entry.roomType;
        je["skirting"] = entry.skirting ? Json(*entry.skirting) : Json(nullptr);
        je["cornice"] = entry.cornice ? Json(*entry.cornice) : Json(nullptr);
        rooms.push_back(std::move(je));
    }
    out["room_types"] = std::move(rooms);
    return out;
}

// Reads the plan's architectural details. Every key may be missing, which keeps its default.
PlanDetails readDetails(const Json& j, const std::string& where)
{
    expectObject(j, where, {"coping", "slab_edge", "assets", "room_types"});
    PlanDetails d;
    if (auto it = j.find("coping"); it != j.end()) {
        const std::string at = child(where, "coping");
        expectObject(*it, at, {"enabled", "thickness", "overhang", "material"});
        d.coping.enabled = getBoolOr(*it, "enabled", at, d.coping.enabled);
        d.coping.thickness = getNumberOr(*it, "thickness", at, d.coping.thickness);
        d.coping.overhang = getNumberOr(*it, "overhang", at, d.coping.overhang);
        d.coping.material = getOptionalString(*it, "material", at);
    }
    if (auto it = j.find("slab_edge"); it != j.end()) {
        const std::string at = child(where, "slab_edge");
        expectObject(*it, at, {"enabled", "profile", "height", "depth", "material"});
        d.slabEdge.enabled = getBoolOr(*it, "enabled", at, d.slabEdge.enabled);
        if (it->contains("profile")) d.slabEdge.profile = getString(*it, "profile", at);
        d.slabEdge.height = getNumberOr(*it, "height", at, d.slabEdge.height);
        d.slabEdge.depth = getNumberOr(*it, "depth", at, d.slabEdge.depth);
        d.slabEdge.material = getOptionalString(*it, "material", at);
    }
    if (auto it = j.find("assets"); it != j.end()) {
        const std::string at = child(where, "assets");
        expectObject(*it, at, {"skirting", "cornice", "casing", "sill", "coping", "slab_edge"});
        for (std::string_view role : kDetailAssetRoles) {
            const std::string key(role);
            if (std::optional<PartAsset>* field = detailAssetField(d, role)) {
                *field = readOptionalPartAsset(*it, key.c_str(), at);
            }
        }
    }
    if (const Json* rooms = getArray(j, "room_types", where, false)) {
        for (std::size_t i = 0; i < rooms->size(); ++i) {
            const std::string at = child(where, "room_types") + "/" + std::to_string(i);
            const Json& je = (*rooms)[i];
            expectObject(je, at, {"room_type", "skirting", "cornice"});
            RoomTypeTrim entry;
            entry.roomType = getString(je, "room_type", at);
            entry.skirting = getOptionalBool(je, "skirting", at);
            entry.cornice = getOptionalBool(je, "cornice", at);
            d.roomTypes.push_back(std::move(entry));
        }
    }
    return d;
}

}

// Turns a plan into its plan.json form.
Json planToJson(const Plan& plan)
{
    Json out = Json::object();
    out["format"] = std::string(kPlanFormatName);
    out["version"] = kPlanFormatVersion;

    Json scale = Json::object();
    scale["pixels_per_metre"] = plan.scale.pixelsPerMetre ? Json(*plan.scale.pixelsPerMetre) : Json(nullptr);
    out["scale"] = std::move(scale);

    const auto optString = optionalText;
    const auto optNumber = optionalNumber;

    Json floors = Json::array();
    for (const Floor& f : plan.floors) {
        Json jf = Json::object();
        jf["id"] = f.id;
        jf["name"] = f.name;
        jf["image"] = optString(f.image);
        jf["ceiling_height"] = f.ceilingHeight;

        Json points = Json::array();
        for (const Point& p : f.points) {
            Json jp = Json::object();
            jp["id"] = p.id;
            jp["x"] = p.x;
            jp["y"] = p.y;
            jp["corner_radius"] = p.cornerRadius;
            points.push_back(std::move(jp));
        }
        jf["points"] = std::move(points);

        Json walls = Json::array();
        for (const Wall& w : f.walls) {
            Json jw = Json::object();
            jw["id"] = w.id;
            jw["from"] = w.from;
            jw["to"] = w.to;
            jw["thickness"] = w.thickness;
            jw["height"] = optNumber(w.height);
            jw["bulge"] = w.bulge;
            jw["material_inside"] = optString(w.materialInside);
            jw["material_outside"] = optString(w.materialOutside);
            jw["cladding"] = claddingToJson(w.cladding);
            if (w.kind != WallKind::Solid) jw["kind"] = std::string(wallKindName(w.kind));
            if (w.beam) jw["beam"] = *w.beam;
            if (w.curtain) jw["curtain"] = curtainToJson(*w.curtain);
            if (w.halfTimber) jw["half_timber"] = halfTimberToJson(*w.halfTimber);
            if (w.log) jw["log"] = logWallToJson(*w.log);
            if (w.lean != 0.0) jw["lean"] = w.lean;
            if (w.batter != 0.0) jw["batter"] = w.batter;
            walls.push_back(std::move(jw));
        }
        jf["walls"] = std::move(walls);

        Json rooms = Json::array();
        for (const Room& r : f.rooms) {
            Json jr = Json::object();
            jr["id"] = r.id;
            jr["type"] = optString(r.type);
            Json rw = Json::array();
            for (const Id& id : r.walls) rw.push_back(id);
            jr["walls"] = std::move(rw);
            jr["floor_material"] = optString(r.floorMaterial);
            jr["wall_material"] = optString(r.wallMaterial);
            jr["ceiling_material"] = optString(r.ceilingMaterial);
            if (r.falseCeiling) jr["false_ceiling"] = falseCeilingToJson(*r.falseCeiling);
            if (r.interiorStyle) jr["interior_style"] = *r.interiorStyle;
            if (r.levelOffset != 0.0) jr["level_offset"] = r.levelOffset;
            if (r.ceilingHeight) jr["ceiling_height"] = *r.ceilingHeight;
            if (!r.galleryRailing) jr["gallery_railing"] = false;
            if (r.galleryRailingStyle) jr["gallery_railing_style"] = *r.galleryRailingStyle;
            rooms.push_back(std::move(jr));
        }
        jf["rooms"] = std::move(rooms);

        Json openings = Json::array();
        for (const Opening& o : f.openings) {
            Json jo = Json::object();
            jo["id"] = o.id;
            jo["wall"] = o.wall;
            jo["offset"] = o.offset;
            jo["type"] = std::string(openingTypeName(o.type));
            jo["shape"] = o.shape;
            jo["width"] = o.width;
            jo["height"] = o.height;
            jo["sill"] = o.sill;
            jo["hinge"] = std::string(hingeEndName(o.hinge));
            jo["swing"] = std::string(wallSideName(o.swing));
            jo["frame"] = optString(o.frame);
            jo["auto_frame"] = o.autoFrame;
            jo["fill"] = optString(o.fill);
            jo["fit"] = std::string(openingFitName(o.fit));
            Json trim = Json::object();
            trim["frame"] = o.trim.frame ? Json(*o.trim.frame) : Json(nullptr);
            trim["casing"] = o.trim.casing ? Json(*o.trim.casing) : Json(nullptr);
            trim["sill"] = o.trim.sill ? Json(*o.trim.sill) : Json(nullptr);
            trim["casing_profile"] = optString(o.trim.casingProfile);
            jo["trim"] = std::move(trim);
            jo["depth"] = o.depth ? Json(*o.depth) : Json(nullptr);
            if (o.surround) jo["surround"] = surroundToJson(*o.surround);
            if (o.corner) jo["corner"] = true;
            if (o.cornerPost) jo["corner_post"] = *o.cornerPost;
            if (o.cornerPostAsset) jo["corner_post_asset"] = partAssetToJson(*o.cornerPostAsset);
            if (o.stepsAsset) jo["steps_asset"] = partAssetToJson(*o.stepsAsset);
            if (o.jali) jo["jali"] = jaliToJson(*o.jali);
            openings.push_back(std::move(jo));
        }
        jf["openings"] = std::move(openings);

        Json items = Json::array();
        for (const Item& it : f.items) {
            Json ji = Json::object();
            ji["id"] = it.id;
            ji["asset"] = it.asset.empty() ? Json(nullptr) : Json(it.asset);
            ji["room"] = optString(it.room);
            ji["x"] = it.x;
            ji["y"] = it.y;
            ji["z"] = it.z;
            ji["rotation"] = it.rotation;
            ji["wall"] = optString(it.wall);
            Json size = Json::object();
            size["width"] = it.size.width;
            size["depth"] = it.size.depth;
            size["height"] = it.size.height;
            ji["size"] = std::move(size);
            if (it.assetSize) {
                Json library = Json::object();
                library["width"] = it.assetSize->width;
                library["depth"] = it.assetSize->depth;
                library["height"] = it.assetSize->height;
                ji["asset_size"] = std::move(library);
            }
            ji["generator"] = it.generator ? generatorUseToJson(*it.generator) : Json(nullptr);
            ji["on"] = optString(it.on);
            if (it.tiltX != 0.0) ji["tilt_x"] = it.tiltX;
            if (it.tiltY != 0.0) ji["tilt_y"] = it.tiltY;
            if (it.onCeiling) ji["on_ceiling"] = true;
            ji["materials"] = lookMaterialsToJson(it.materials);
            ji["hidden_parts"] = lookPartsToJson(it.hiddenParts);
            items.push_back(std::move(ji));
        }
        jf["items"] = std::move(items);

        jf["slab_thickness"] = f.slabThickness;
        Json offset = Json::object();
        offset["x"] = f.imageOffset.x;
        offset["y"] = f.imageOffset.y;
        jf["image_offset"] = std::move(offset);

        Json stairs = Json::array();
        for (const Stair& st : f.stairs) {
            Json js = Json::object();
            js["id"] = st.id;
            js["type"] = st.type;
            js["x"] = st.x;
            js["y"] = st.y;
            js["rotation"] = st.rotation;
            js["width"] = st.width;
            js["turn"] = std::string(stairTurnName(st.turn));
            js["material"] = optString(st.material);
            js["rise"] = optNumber(st.rise);
            js["cheeks"] = st.cheeks;
            js["railing"] = st.railing;
            if (st.asset) {
                Json ja = Json::object();
                ja["id"] = st.asset->id;
                Json size = Json::object();
                size["width"] = st.asset->size.width;
                size["depth"] = st.asset->size.depth;
                size["height"] = st.asset->size.height;
                ja["size"] = std::move(size);
                ja["top"] = st.asset->top;
                ja["materials"] = lookMaterialsToJson(st.asset->materials);
                ja["hidden_parts"] = lookPartsToJson(st.asset->hiddenParts);
                js["asset"] = std::move(ja);
            } else {
                js["asset"] = nullptr;
            }
            if (st.toFloor) js["to_floor"] = *st.toFloor;
            if (st.landingStart) js["landing_start"] = *st.landingStart;
            if (st.landingEnd) js["landing_end"] = *st.landingEnd;
            if (st.down) js["down"] = true;
            stairs.push_back(std::move(js));
        }
        jf["stairs"] = std::move(stairs);

        Json lights = Json::array();
        for (const LightMarker& l : f.lights) {
            Json jl = Json::object();
            jl["id"] = l.id;
            jl["kind"] = std::string(lightKindName(l.kind));
            jl["room"] = optString(l.room);
            jl["x"] = l.x;
            jl["y"] = l.y;
            jl["z"] = l.z;
            if (l.asset) jl["asset"] = *l.asset;
            if (l.fixture) jl["fixture"] = *l.fixture;
            if (l.role) jl["role"] = std::string(lightRoleName(*l.role));
            if (l.rotation != 0.0) jl["rotation"] = l.rotation;
            if (l.lumens) jl["lumens"] = *l.lumens;
            if (l.kelvin) jl["kelvin"] = *l.kelvin;
            if (l.ies) jl["ies"] = *l.ies;
            if (l.iesBrightness) jl["ies_brightness"] = true;
            if (!l.scenes.empty()) {
                Json scenes = Json::object();
                for (const SceneLevel& scene : l.scenes) scenes[scene.scene] = scene.level;
                jl["scenes"] = std::move(scenes);
            }
            if (l.planned) jl["planned"] = true;
            lights.push_back(std::move(jl));
        }
        jf["lights"] = std::move(lights);
        jf["decks"] = decksToJson(f.decks);
        jf["railings"] = railingsToJson(f.railings);
        jf["canopies"] = canopiesToJson(f.canopies);
        jf["dormers"] = dormersToJson(f.dormers);
        jf["light_strips"] = lightStripsToJson(f.lightStrips);
        if (!f.slatScreens.empty()) jf["slat_screens"] = slatScreensToJson(f.slatScreens);
        if (!f.flats.empty()) jf["flats"] = flatsToJson(f.flats);
        if (!f.columns.empty()) jf["columns"] = columnsToJson(f.columns);
        if (!f.pergolas.empty()) jf["pergolas"] = pergolasToJson(f.pergolas);
        if (!f.awnings.empty()) jf["awnings"] = awningsToJson(f.awnings);
        if (!f.bands.empty()) jf["bands"] = bandsToJson(f.bands);
        if (!f.lightWells.empty()) jf["light_wells"] = lightWellsToJson(f.lightWells);
        if (!f.bayWindows.empty()) jf["bay_windows"] = bayWindowsToJson(f.bayWindows);
        if (!f.voids.empty()) jf["voids"] = floorVoidsToJson(f.voids);
        if (!f.fixtures.empty()) jf["ceiling_fixtures"] = fixtureSetsToJson(f.fixtures);
        if (!f.decals.empty()) jf["decals"] = decalsToJson(f.decals);
        if (!f.shells.empty()) jf["shells"] = shellsToJson(f.shells);
        if (!f.stepsAtDoors) jf["steps_at_doors"] = false;
        floors.push_back(std::move(jf));
    }
    out["floors"] = std::move(floors);
    out["roof"] = roofSettingsToJson(plan.roof);
    Json sections = Json::array();
    for (const RoofSection& r : plan.roofSections) {
        Json jr = Json::object();
        jr["id"] = r.id;
        jr["floor"] = r.floor;
        jr["x"] = r.x;
        jr["y"] = r.y;
        jr["settings"] = roofSettingsToJson(r.settings);
        jr["material"] = optString(r.material);
        sections.push_back(std::move(jr));
    }
    out["roof_sections"] = std::move(sections);
    out["ground_floor"] = optString(plan.groundFloor);
    out["site"] = siteToJson(plan.site);
    out["foundation"] = foundationToJson(plan.foundation);
    if (!plan.stairCores.empty()) out["stair_cores"] = stairCoresToJson(plan.stairCores);
    if (!plan.frames.empty()) out["frames"] = framesToJson(plan.frames);
    if (plan.ruin) out["ruin"] = ruinToJson(*plan.ruin);
    if (!plan.surfaceUvs.empty()) out["surface_uvs"] = surfaceUvsToJson(plan.surfaceUvs);
    if (plan.interiorStyle) out["interior_style"] = *plan.interiorStyle;
    if (!isDefaultDetails(plan.details)) out["details"] = detailsToJson(plan.details);
    if (plan.lightScene) out["light_scene"] = *plan.lightScene;
    return out;
}

// Reads a plan from its plan.json form.
PlanRead planFromJson(const Json& json)
{
    PlanRead result;
    try {
        Json copy = json;
        prepare(copy, kPlanFormatName, kPlanFormatVersion, planMigrations(), result.fileVersion, result.migrated);
        expectObject(copy, "", {"format", "version", "scale", "floors", "roof", "roof_sections", "ground_floor", "site", "foundation",
                              "stair_cores", "frames", "ruin", "surface_uvs", "interior_style", "details", "light_scene"});

        Plan plan;
        auto sit = copy.find("scale");
        if (sit != copy.end()) {
            expectObject(*sit, "/scale", {"pixels_per_metre"});
            plan.scale.pixelsPerMetre = getOptionalNumber(*sit, "pixels_per_metre", "/scale");
        }
        const Json* floors = getArray(copy, "floors", "", true);
        for (std::size_t i = 0; i < floors->size(); ++i) {
            plan.floors.push_back(readFloor((*floors)[i], "/floors/" + std::to_string(i)));
        }
        if (auto rit = copy.find("roof"); rit != copy.end()) plan.roof = readRoofSettings(*rit, "/roof");
        if (const Json* sections = getArray(copy, "roof_sections", "", false)) {
            for (std::size_t i = 0; i < sections->size(); ++i) {
                plan.roofSections.push_back(readRoofSection((*sections)[i], "/roof_sections/" + std::to_string(i)));
            }
        }
        plan.groundFloor = getOptionalString(copy, "ground_floor", "");
        if (auto siteIt = copy.find("site"); siteIt != copy.end()) plan.site = readSite(*siteIt, "/site");
        if (auto fit = copy.find("foundation"); fit != copy.end()) plan.foundation = readFoundation(*fit, "/foundation");
        plan.stairCores = readList<StairCore>(copy, "stair_cores", "", readStairCore);
        plan.frames = readList<FacadeFrame>(copy, "frames", "", readFrame);
        if (auto rit = copy.find("ruin"); rit != copy.end() && !rit->is_null()) plan.ruin = readRuin(*rit, "/ruin");
        plan.surfaceUvs = readList<SurfaceUv>(copy, "surface_uvs", "", readSurfaceUv);
        plan.interiorStyle = getOptionalString(copy, "interior_style", "");
        if (auto dit = copy.find("details"); dit != copy.end() && !dit->is_null()) plan.details = readDetails(*dit, "/details");
        plan.lightScene = getOptionalString(copy, "light_scene", "");
        if (Status s = checkPlan(plan); !s.ok()) {
            refuse(s.message, s.where);
        }
        result.plan = std::move(plan);
    } catch (const ReadError& e) {
        result.status = e.status;
        result.plan = Plan{};
    } catch (const std::exception& e) {
        result.status = fail(ErrorCode::BadFile, std::string("The plan could not be read: ") + e.what());
        result.plan = Plan{};
    }
    return result;
}

namespace {

// Turns default sizes into their project.json form.
Json defaultsToJson(const DefaultSizes& d)
{
    Json out = Json::object();
    out["ceiling_height"] = d.ceilingHeight;
    out["door_width"] = d.doorWidth;
    out["door_height"] = d.doorHeight;
    out["window_width"] = d.windowWidth;
    out["window_height"] = d.windowHeight;
    out["window_sill"] = d.windowSill;
    out["wall_item_centre"] = d.wallItemCentre;
    return out;
}

// Turns the trim settings into their project.json form.
Json trimToJson(const TrimSettings& trim)
{
    Json out = Json::object();
    for (TrimKind kind : {TrimKind::Skirting, TrimKind::Cornice, TrimKind::Casing, TrimKind::Sill, TrimKind::Railing}) {
        const TrimStyle& style = trimStyle(trim, kind);
        Json js = Json::object();
        js["enabled"] = style.enabled;
        js["profile"] = style.profile;
        js["height"] = style.height;
        js["depth"] = style.depth;
        out[std::string(trimKindName(kind))] = std::move(js);
    }
    out["railing_height"] = trim.railingHeight;
    return out;
}

// Turns the variation settings into their project.json form.
Json variationToJson(const VariationSettings& v)
{
    Json out = Json::object();
    out["seed"] = v.seed;
    out["furniture"] = v.furniture;
    out["materials"] = v.materials;
    return out;
}

// Turns the lighting settings into their project.json form.
Json lightingToJson(const Lighting& l)
{
    Json sun = Json::object();
    sun["enabled"] = l.sun.enabled;
    sun["mode"] = std::string(sunModeName(l.sun.mode));
    sun["time"] = l.sun.time;
    sun["latitude"] = l.sun.latitude;
    sun["north"] = l.sun.north;
    sun["azimuth"] = l.sun.azimuth;
    sun["elevation"] = l.sun.elevation;
    sun["strength"] = l.sun.strength;
    Json sky = Json::object();
    sky["enabled"] = l.sky.enabled;
    sky["strength"] = l.sky.strength;
    Json out = Json::object();
    out["sun"] = std::move(sun);
    out["sky"] = std::move(sky);
    return out;
}

// Reads the lighting settings, missing fields keeping their defaults.
Lighting readLighting(const Json& j, const std::string& where)
{
    expectObject(j, where, {"sun", "sky"});
    Lighting l;
    if (auto sit = j.find("sun"); sit != j.end()) {
        const std::string at = child(where, "sun");
        expectObject(*sit, at, {"enabled", "mode", "time", "latitude", "north", "azimuth", "elevation", "strength"});
        SunSettings& s = l.sun;
        s.enabled = getBoolOr(*sit, "enabled", at, s.enabled);
        if (sit->contains("mode")) {
            const auto mode = sunModeFromName(getString(*sit, "mode", at));
            if (!mode) refuse("The sun mode must be \"time\" or \"direction\".", child(at, "mode"));
            s.mode = *mode;
        }
        s.time = getNumberOr(*sit, "time", at, s.time);
        s.latitude = getNumberOr(*sit, "latitude", at, s.latitude);
        s.north = getNumberOr(*sit, "north", at, s.north);
        s.azimuth = getNumberOr(*sit, "azimuth", at, s.azimuth);
        s.elevation = getNumberOr(*sit, "elevation", at, s.elevation);
        s.strength = getNumberOr(*sit, "strength", at, s.strength);
    }
    if (auto kit = j.find("sky"); kit != j.end()) {
        const std::string at = child(where, "sky");
        expectObject(*kit, at, {"enabled", "strength"});
        l.sky.enabled = getBoolOr(*kit, "enabled", at, l.sky.enabled);
        l.sky.strength = getNumberOr(*kit, "strength", at, l.sky.strength);
    }
    if (Status s = checkLighting(l); !s.ok()) refuse(s.message, s.where.empty() ? where : s.where);
    return l;
}

// Adds the choices of BudgetChoices.h to a budget's JSON, each only when it is not at its defaults.
void addBudgetChoices(Json& out, const ExportBudget& b)
{
    if (Json v = partTextureBudgetToJson(b.partTextures); !v.is_null()) out["part_textures"] = std::move(v);
    if (Json v = lightBudgetToJson(b.lightBudget); !v.is_null()) out["light_budget"] = std::move(v);
    if (Json v = cullBudgetToJson(b.cull); !v.is_null()) out["cull"] = std::move(v);
    if (Json v = farProxyBudgetToJson(b.farProxy); !v.is_null()) out["far_proxy"] = std::move(v);
}

// Turns the game budget into its project.json form.
Json budgetToJson(const ExportBudget& b)
{
    Json out = Json::object();
    out["materials"] = b.materials;
    out["texture_size"] = b.textureSize ? Json(*b.textureSize) : Json(nullptr);
    out["small_item_texture_size"] = b.smallItemTextureSize ? Json(*b.smallItemTextureSize) : Json(nullptr);
    out["building_triangles"] = b.buildingTriangles;
    out["item_triangles"] = b.itemTriangles;
    if (b.drawCalls) out["draw_calls"] = *b.drawCalls;
    if (b.textureMemory) out["texture_memory_bytes"] = *b.textureMemory;
    if (b.lights) out["lights"] = *b.lights;
    if (b.shadowLights) out["shadow_lights"] = *b.shadowLights;
    addBudgetChoices(out, b);
    return out;
}

// Reads one whole number of the budget, missing keeping the fallback.
long long budgetWholeNumber(const Json& j, const char* key, const std::string& where, long long fallback)
{
    auto it = j.find(key);
    if (it == j.end()) return fallback;
    if (!it->is_number_integer()) refuse(std::string("The field \"") + key + "\" must be a whole number.", child(where, key));
    return it->get<long long>();
}

// Reads one texture cap of the budget: null or missing is full size.
std::optional<int> budgetTextureCap(const Json& j, const char* key, const std::string& where, const char* what)
{
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return std::nullopt;
    const long long size = budgetWholeNumber(j, key, where, 0);
    // Values far outside the range are refused here so the narrowing below never wraps.
    if (size < 0 || size > 1000000) {
        refuse(std::string("The ") + what + " must be a power of two from 128 to 8192, or null for full size.", child(where, key));
    }
    return static_cast<int>(size);
}

// Reads the game budget, missing fields keeping their defaults.
ExportBudget readBudget(const Json& j, const std::string& where)
{
    expectObject(j, where, {"materials", "texture_size", "small_item_texture_size", "building_triangles", "item_triangles",
                            "draw_calls", "texture_memory_bytes", "lights", "shadow_lights", "part_textures", "light_budget",
                            "cull", "far_proxy"});
    ExportBudget b;
    const long long materials = budgetWholeNumber(j, "materials", where, b.materials);
    if (materials < 0 || materials > 1000000) refuse("The material budget must be a whole number from 1 to 1000.", child(where, "materials"));
    b.materials = static_cast<int>(materials);
    b.textureSize = budgetTextureCap(j, "texture_size", where, "texture size");
    b.smallItemTextureSize = budgetTextureCap(j, "small_item_texture_size", where, "small item texture size");
    b.buildingTriangles = budgetWholeNumber(j, "building_triangles", where, b.buildingTriangles);
    b.itemTriangles = budgetWholeNumber(j, "item_triangles", where, b.itemTriangles);
    if (auto it = j.find("draw_calls"); it != j.end() && !it->is_null()) {
        b.drawCalls = static_cast<int>(std::clamp(budgetWholeNumber(j, "draw_calls", where, 0), -1LL, 2000000LL));
    }
    if (auto it = j.find("texture_memory_bytes"); it != j.end() && !it->is_null()) {
        b.textureMemory = budgetWholeNumber(j, "texture_memory_bytes", where, 0);
    }
    if (auto it = j.find("lights"); it != j.end() && !it->is_null()) {
        b.lights = static_cast<int>(std::clamp(budgetWholeNumber(j, "lights", where, 0), -1LL, 2000000LL));
    }
    if (auto it = j.find("shadow_lights"); it != j.end() && !it->is_null()) {
        b.shadowLights = static_cast<int>(std::clamp(budgetWholeNumber(j, "shadow_lights", where, 0), -1LL, 2000000LL));
    }
    const auto choice = [&](const char* key, auto&& read) {
        auto it = j.find(key);
        if (it == j.end()) return;
        if (Status s = read(*it); !s.ok()) refuse(s.message, child(where, key));
    };
    choice("part_textures", [&](const Json& v) { return partTextureBudgetFromJson(v, b.partTextures); });
    choice("light_budget", [&](const Json& v) { return lightBudgetFromJson(v, b.lightBudget); });
    choice("cull", [&](const Json& v) { return cullBudgetFromJson(v, b.cull); });
    choice("far_proxy", [&](const Json& v) { return farProxyBudgetFromJson(v, b.farProxy); });
    if (Status s = checkExportBudget(b); !s.ok()) refuse(s.message, where);
    return b;
}

// Writes the look settings of a project.
Json lookToJson(const LookSettings& look)
{
    Json out = Json::object();
    if (look.weathering) {
        Json w = Json::object();
        w["amount"] = look.weathering->amount;
        w["dirt_height"] = look.weathering->dirtHeight;
        w["streaks"] = look.weathering->streaks;
        w["edge_wear"] = look.weathering->edgeWear;
        w["seed"] = look.weathering->seed;
        out["weathering"] = std::move(w);
    } else {
        out["weathering"] = nullptr;
    }
    out["bevel"] = optionalNumber(look.bevel);
    out["weighted_normals"] = look.weightedNormals;
    out["tiling_breakup"] = look.tilingBreakup;
    return out;
}

// Reads the look settings of a project.
LookSettings readLook(const Json& j, const std::string& where)
{
    expectObject(j, where, {"weathering", "bevel", "weighted_normals", "tiling_breakup"});
    LookSettings look;
    if (auto wit = j.find("weathering"); wit != j.end() && !wit->is_null()) {
        const std::string at = child(where, "weathering");
        expectObject(*wit, at, {"amount", "dirt_height", "streaks", "edge_wear", "seed"});
        Weathering w;
        w.amount = getNumberOr(*wit, "amount", at, w.amount);
        w.dirtHeight = getNumberOr(*wit, "dirt_height", at, w.dirtHeight);
        w.streaks = getBoolOr(*wit, "streaks", at, true);
        w.edgeWear = getBoolOr(*wit, "edge_wear", at, true);
        if (auto sit = wit->find("seed"); sit != wit->end()) {
            if (!sit->is_number_integer() || sit->get<long long>() < 0 || sit->get<long long>() > kMaxWeatheringSeed) {
                refuse("The seed must be a whole number from 0 to 2147483647.", child(at, "seed"));
            }
            w.seed = static_cast<int>(sit->get<long long>());
        }
        look.weathering = w;
    }
    look.bevel = getOptionalNumber(j, "bevel", where);
    look.weightedNormals = getBoolOr(j, "weighted_normals", where, false);
    look.tilingBreakup = getBoolOr(j, "tiling_breakup", where, false);
    if (Status s = checkLookSettings(look, where); !s.ok()) refuse(s.message, s.where.empty() ? where : s.where);
    return look;
}

// Turns the default materials into their project.json form, every surface written.
Json materialsToJson(const MaterialDefaults& defaults)
{
    Json out = Json::object();
    for (const Surface surface : allSurfaces()) {
        const std::optional<std::string>& value = materialDefault(defaults, surface);
        out[std::string(surfaceName(surface))] = value ? Json(*value) : Json(nullptr);
    }
    return out;
}

}

// Turns project settings into their project.json form.
Json settingsToJson(const ProjectSettings& settings)
{
    Json out = Json::object();
    out["format"] = std::string(kProjectFormatName);
    out["version"] = kProjectFormatVersion;
    out["name"] = settings.name;
    out["export_mode"] = std::string(exportModeName(settings.exportMode));
    out["grid_size"] = settings.gridSize;
    out["defaults"] = defaultsToJson(settings.defaults);
    out["materials"] = materialsToJson(settings.materials);
    out["trim"] = trimToJson(settings.trim);
    out["variation"] = variationToJson(settings.variation);
    out["lighting"] = lightingToJson(settings.lighting);
    out["budget"] = budgetToJson(settings.budget);
    if (settings.qualityTarget != "full") out["quality_target"] = settings.qualityTarget;
    if (!(settings.look == LookSettings{})) out["look"] = lookToJson(settings.look);
    return out;
}

// Reads project settings from their project.json form.
SettingsRead settingsFromJson(const Json& json)
{
    SettingsRead result;
    try {
        Json copy = json;
        prepare(copy, kProjectFormatName, kProjectFormatVersion, projectMigrations(), result.fileVersion, result.migrated);
        expectObject(copy, "", {"format", "version", "name", "export_mode", "grid_size", "defaults", "materials", "trim",
                                "variation", "lighting", "budget", "quality_target", "look"});

        ProjectSettings settings;
        settings.name = getString(copy, "name", "");
        if (settings.name.empty()) refuse("The project name is empty.", "/name");
        if (copy.contains("export_mode")) {
            const auto mode = exportModeFromName(getString(copy, "export_mode", ""));
            if (!mode) refuse("The export mode must be \"single\" or \"grouped\".", "/export_mode");
            settings.exportMode = *mode;
        }
        settings.gridSize = getNumberOr(copy, "grid_size", "", kDefaultGridSize);
        if (!(settings.gridSize > 0.0)) refuse("The grid size must be a number above zero.", "/grid_size");
        if (auto dit = copy.find("defaults"); dit != copy.end()) {
            expectObject(*dit, "/defaults",
                         {"ceiling_height", "door_width", "door_height", "window_width", "window_height", "window_sill", "wall_item_centre"});
            DefaultSizes& d = settings.defaults;
            d.ceilingHeight = getNumberOr(*dit, "ceiling_height", "/defaults", d.ceilingHeight);
            d.doorWidth = getNumberOr(*dit, "door_width", "/defaults", d.doorWidth);
            d.doorHeight = getNumberOr(*dit, "door_height", "/defaults", d.doorHeight);
            d.windowWidth = getNumberOr(*dit, "window_width", "/defaults", d.windowWidth);
            d.windowHeight = getNumberOr(*dit, "window_height", "/defaults", d.windowHeight);
            d.windowSill = getNumberOr(*dit, "window_sill", "/defaults", d.windowSill);
            d.wallItemCentre = getNumberOr(*dit, "wall_item_centre", "/defaults", d.wallItemCentre);
            if (Status s = checkDefaultSizes(d); !s.ok()) refuse(s.message, "/defaults");
        }
        if (auto mit = copy.find("materials"); mit != copy.end()) {
            expectObject(*mit, "/materials", {"wall_inside", "wall_outside", "wall_top", "floor", "ceiling", "door", "frame", "glass", "handle",
                          "roof", "flat_roof", "stair", "trim", "railing", "deck", "foundation", "ground", "paving", "fence",
                          "boundary_wall"});
            for (const Surface surface : allSurfaces()) {
                const std::string key(surfaceName(surface));
                if (!mit->contains(key)) continue;
                setMaterialDefault(settings.materials, surface, getOptionalString(*mit, key.c_str(), "/materials"));
            }
            if (Status s = checkMaterialDefaults(settings.materials); !s.ok()) refuse(s.message, s.where);
        }
        if (auto tit = copy.find("trim"); tit != copy.end()) {
            expectObject(*tit, "/trim", {"skirting", "cornice", "casing", "sill", "railing", "railing_height"});
            for (TrimKind kind : {TrimKind::Skirting, TrimKind::Cornice, TrimKind::Casing, TrimKind::Sill, TrimKind::Railing}) {
                const std::string key(trimKindName(kind));
                auto sit = tit->find(key);
                if (sit == tit->end()) continue;
                const std::string at = "/trim/" + key;
                expectObject(*sit, at, {"enabled", "profile", "height", "depth"});
                TrimStyle& style = trimStyle(settings.trim, kind);
                style.enabled = getBoolOr(*sit, "enabled", at, style.enabled);
                if (sit->contains("profile")) style.profile = getString(*sit, "profile", at);
                style.height = getNumberOr(*sit, "height", at, style.height);
                style.depth = getNumberOr(*sit, "depth", at, style.depth);
            }
            settings.trim.railingHeight = getNumberOr(*tit, "railing_height", "/trim", settings.trim.railingHeight);
            if (Status s = checkTrimSettings(settings.trim); !s.ok()) refuse(s.message, "/trim");
        }
        if (auto vit = copy.find("variation"); vit != copy.end()) {
            expectObject(*vit, "/variation", {"seed", "furniture", "materials"});
            if (auto seed = vit->find("seed"); seed != vit->end()) {
                if (!seed->is_number_integer() || seed->get<long long>() < 0 || seed->get<long long>() > 4294967295LL) {
                    refuse("The seed must be a whole number from 0 to 4294967295.", "/variation/seed");
                }
                settings.variation.seed = static_cast<std::uint32_t>(seed->get<long long>());
            }
            settings.variation.furniture = getBoolOr(*vit, "furniture", "/variation", true);
            settings.variation.materials = getBoolOr(*vit, "materials", "/variation", true);
        }
        if (auto lit = copy.find("lighting"); lit != copy.end()) settings.lighting = readLighting(*lit, "/lighting");
        if (auto bit = copy.find("budget"); bit != copy.end()) settings.budget = readBudget(*bit, "/budget");
        if (copy.contains("quality_target")) {
            const std::string target = getString(copy, "quality_target", "");
            const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; };
            if (target.empty() || target.size() > 64 || !std::all_of(target.begin(), target.end(), plain)) {
                refuse("The quality target must be a lower case name.", "/quality_target");
            }
            settings.qualityTarget = target;
        }
        if (auto lit = copy.find("look"); lit != copy.end() && !lit->is_null()) settings.look = readLook(*lit, "/look");
        result.settings = std::move(settings);
    } catch (const ReadError& e) {
        result.status = e.status;
    } catch (const std::exception& e) {
        result.status = fail(ErrorCode::BadFile, std::string("The project settings could not be read: ") + e.what());
    }
    return result;
}

// Runs upgrade steps until the JSON reaches the current version.
Status migrateJson(Json& json, int currentVersion, std::span<const Migration> steps)
{
    if (!json.is_object()) return fail(ErrorCode::BadFile, "The file must hold one JSON object.");
    auto it = json.find("version");
    if (it == json.end()) return fail(ErrorCode::BadFile, "The field \"version\" is missing.", "/version");
    if (!it->is_number_integer()) return fail(ErrorCode::BadFile, "The version must be a whole number.", "/version");
    long long version = it->get<long long>();
    if (version < 1) return fail(ErrorCode::BadFile, "The version must be 1 or more.", "/version");
    if (version > currentVersion) {
        return fail(ErrorCode::UnsupportedVersion,
                    "This file is version " + std::to_string(version) + ", but this Plynth reads up to version "
                        + std::to_string(currentVersion) + ". Update Plynth to open it.",
                    "/version");
    }
    while (version < currentVersion) {
        const Migration* found = nullptr;
        for (const Migration& m : steps) {
            if (m.fromVersion == version) {
                found = &m;
                break;
            }
        }
        if (!found || !found->step) {
            return fail(ErrorCode::BadFile, "There is no upgrade step from version " + std::to_string(version) + ".", "/version");
        }
        if (Status s = found->step(json); !s.ok()) return s;
        ++version;
        json["version"] = version;
    }
    return {};
}

namespace {

// Version 1 to 2: every opening gets a hinge and a swing.
Status migratePlan1To2(Json& json)
{
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (!floor.is_object()) continue;
        auto openings = floor.find("openings");
        if (openings == floor.end() || !openings->is_array()) continue;
        for (Json& opening : *openings) {
            if (!opening.is_object()) continue;
            if (!opening.contains("hinge")) opening["hinge"] = "start";
            if (!opening.contains("swing")) opening["swing"] = "right";
        }
    }
    return {};
}

// Version 1 to 2: the project gets the built-in default sizes.
Status migrateProject1To2(Json& json)
{
    if (!json.is_object()) return {};
    if (!json.contains("defaults")) json["defaults"] = defaultsToJson(DefaultSizes{});
    return {};
}

// Version 2 to 3: every floor gets an empty list of items.
Status migratePlan2To3(Json& json)
{
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (floor.is_object() && !floor.contains("items")) floor["items"] = Json::array();
    }
    return {};
}

// Version 2 to 3: the defaults get the wall item centre.
Status migrateProject2To3(Json& json)
{
    if (!json.is_object()) return {};
    auto defaults = json.find("defaults");
    if (defaults == json.end() || !defaults->is_object()) return {};
    if (!defaults->contains("wall_item_centre")) (*defaults)["wall_item_centre"] = kDefaultWallItemCentre;
    return {};
}

// Version 3 to 4: every room gets an empty wall material.
Status migratePlan3To4(Json& json)
{
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (!floor.is_object()) continue;
        auto rooms = floor.find("rooms");
        if (rooms == floor.end() || !rooms->is_array()) continue;
        for (Json& room : *rooms) {
            if (room.is_object() && !room.contains("wall_material")) room["wall_material"] = nullptr;
        }
    }
    return {};
}

// Version 3 to 4: the project gets the built-in default materials.
Status migrateProject3To4(Json& json)
{
    if (!json.is_object()) return {};
    if (!json.contains("materials")) json["materials"] = materialsToJson(MaterialDefaults{});
    return {};
}


// Version 4 to 5: floors get a slab, an image offset and no stairs, and the plan gets the default roof.
Status migratePlan4To5(Json& json)
{
    if (!json.is_object()) return {};
    if (auto floors = json.find("floors"); floors != json.end() && floors->is_array()) {
        for (Json& floor : *floors) {
            if (!floor.is_object()) continue;
            if (!floor.contains("slab_thickness")) floor["slab_thickness"] = kDefaultSlabThickness;
            if (!floor.contains("image_offset")) floor["image_offset"] = {{"x", 0.0}, {"y", 0.0}};
            if (!floor.contains("stairs")) floor["stairs"] = Json::array();
        }
    }
    if (!json.contains("roof")) json["roof"] = roofSettingsToJson(RoofSettings{});
    if (!json.contains("roof_sections")) json["roof_sections"] = Json::array();
    return {};
}

// Version 4 to 5: the materials get the roof, flat roof and stair defaults.
Status migrateProject4To5(Json& json)
{
    if (!json.is_object()) return {};
    auto materials = json.find("materials");
    if (materials == json.end() || !materials->is_object()) return {};
    const MaterialDefaults defaults;
    for (const Surface surface : {Surface::Roof, Surface::FlatRoof, Surface::Stair}) {
        const std::string key(surfaceName(surface));
        if (materials->contains(key)) continue;
        const auto& value = materialDefault(defaults, surface);
        (*materials)[key] = value ? Json(*value) : Json(nullptr);
    }
    return {};
}

// Version 5 to 6: every item gets an empty generator.
Status migratePlan5To6(Json& json)
{
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (!floor.is_object()) continue;
        auto items = floor.find("items");
        if (items == floor.end() || !items->is_array()) continue;
        for (Json& item : *items) {
            if (item.is_object() && !item.contains("generator")) item["generator"] = nullptr;
        }
    }
    return {};
}

// Version 6 to 7: floors get no lights, rooms get set dressing and openings pick catalog doors and windows.
Status migratePlan6To7(Json& json)
{
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (!floor.is_object()) continue;
        if (!floor.contains("lights")) floor["lights"] = Json::array();
        if (auto rooms = floor.find("rooms"); rooms != floor.end() && rooms->is_array()) {
            for (Json& room : *rooms) {
                if (room.is_object() && !room.contains("dressing")) room["dressing"] = true;
            }
        }
        if (auto openings = floor.find("openings"); openings != floor.end() && openings->is_array()) {
            for (Json& opening : *openings) {
                if (opening.is_object() && !opening.contains("auto_frame")) opening["auto_frame"] = true;
            }
        }
    }
    return {};
}

// Version 5 to 6: the materials get the trim and railing defaults, and the project gets trim and variation.
Status migrateProject5To6(Json& json)
{
    if (!json.is_object()) return {};
    if (auto materials = json.find("materials"); materials != json.end() && materials->is_object()) {
        const MaterialDefaults defaults;
        for (const Surface surface : {Surface::Trim, Surface::Railing}) {
            const std::string key(surfaceName(surface));
            if (materials->contains(key)) continue;
            const auto& value = materialDefault(defaults, surface);
            (*materials)[key] = value ? Json(*value) : Json(nullptr);
        }
    }
    if (!json.contains("trim")) json["trim"] = trimToJson(TrimSettings{});
    if (!json.contains("variation")) json["variation"] = variationToJson(VariationSettings{});
    return {};
}

// Adds a key to an object unless it is already there.
void addMissing(Json& object, const char* key, Json value)
{
    if (object.is_object() && !object.contains(key)) object[key] = std::move(value);
}

// Adds the plan format 8 fields to one set of roof settings.
void addRoofFields8(Json& settings)
{
    const RoofSettings defaults;
    addMissing(settings, "second_pitch", defaults.secondPitch);
    addMissing(settings, "break_ratio", defaults.breakRatio);
    addMissing(settings, "ridge_offset", defaults.ridgeOffset);
    addMissing(settings, "rise", defaults.rise);
}

// Adds an empty list to every object of a list that lacks it.
void addEmptyListToEach(Json& owner, const char* list, const char* key)
{
    auto it = owner.find(list);
    if (it == owner.end() || !it->is_array()) return;
    for (Json& entry : *it) addMissing(entry, key, Json::array());
}

// Version 7 to 8: walls get cladding, openings a fill, items what they stand on, stairs their outside step fields,
// roof settings the two pitch and curved fields, floors the new lists and the plan the ground floor, site and
// foundation.
Status migratePlan7To8(Json& json)
{
    if (!json.is_object()) return {};
    if (auto floors = json.find("floors"); floors != json.end() && floors->is_array()) {
        for (Json& floor : *floors) {
            if (!floor.is_object()) continue;
            addEmptyListToEach(floor, "walls", "cladding");
            if (auto openings = floor.find("openings"); openings != floor.end() && openings->is_array()) {
                for (Json& opening : *openings) addMissing(opening, "fill", nullptr);
            }
            if (auto items = floor.find("items"); items != floor.end() && items->is_array()) {
                for (Json& item : *items) addMissing(item, "on", nullptr);
            }
            if (auto stairs = floor.find("stairs"); stairs != floor.end() && stairs->is_array()) {
                for (Json& stair : *stairs) {
                    addMissing(stair, "rise", nullptr);
                    addMissing(stair, "cheeks", false);
                    addMissing(stair, "railing", true);
                }
            }
            for (const char* list : {"decks", "railings", "canopies", "dormers", "light_strips"}) addMissing(floor, list, Json::array());
        }
    }
    if (auto roof = json.find("roof"); roof != json.end() && roof->is_object()) addRoofFields8(*roof);
    if (auto sections = json.find("roof_sections"); sections != json.end() && sections->is_array()) {
        for (Json& section : *sections) {
            if (!section.is_object()) continue;
            if (auto settings = section.find("settings"); settings != section.end() && settings->is_object()) addRoofFields8(*settings);
        }
    }
    addMissing(json, "ground_floor", nullptr);
    addMissing(json, "site", siteToJson(Site{}));
    addMissing(json, "foundation", foundationToJson(Foundation{}));
    return {};
}

// Version 9 to 10: nothing to add. A plan without "stair_cores" and "flats" has none.
Status migratePlan9To10(Json&)
{
    return {};
}

// Version 10 to 11: nothing to add. Every key of the 0.4.0 objects is optional.
Status migratePlan10To11(Json&)
{
    return {};
}

// Version 11 to 12: nothing to add. Every key added in 0.4.2 is optional.
Status migratePlan11To12(Json&)
{
    return {};
}

// Version 12 to 13: nothing to add. Every key added in 0.4.3 is optional.
Status migratePlan12To13(Json&)
{
    return {};
}

// Version 13 to 14: nothing to add. An item's tilt_x, tilt_y and on_ceiling are optional and read as upright.
Status migratePlan13To14(Json&)
{
    return {};
}

// Version 14 to 15: nothing to add. Every shape field (level_offset, steps_at_doors, jali, lean, batter, shells and
// decals) is optional and reads as the old behaviour.
Status migratePlan14To15(Json&)
{
    return {};
}

// Version 15 to 16: nothing to add. A decal's style (the style preset that laid it) is optional and an older
// decal reads as one the user placed.
Status migratePlan15To16(Json&)
{
    return {};
}

// Version 16 to 17: set dressing was removed (0.6.0), so every room loses its "dressing" switch.
Status migratePlan16To17(Json& json)
{
    if (!json.is_object()) return {};
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (!floor.is_object()) continue;
        auto rooms = floor.find("rooms");
        if (rooms == floor.end() || !rooms->is_array()) continue;
        for (Json& room : *rooms) {
            if (room.is_object()) room.erase("dressing");
        }
    }
    return {};
}

// Version 17 to 18: nothing is added, because the plan's "details" (issue 298), the light plan keys of a light and the plan's
// "light_scene" are optional, and a plan without them builds as before.
Status migratePlan17To18(Json&)
{
    return {};
}

// Version 18 to 19: nothing is added, because an item's "asset_size" (issue 329) is optional and an older item reads
// as one at its library size.
Status migratePlan18To19(Json&)
{
    return {};
}

// Version 8 to 9: openings get their fit, trim and depth, items their materials and hidden parts, and railings
// their post and panel assets.
Status migratePlan8To9(Json& json)
{
    if (!json.is_object()) return {};
    auto floors = json.find("floors");
    if (floors == json.end() || !floors->is_array()) return {};
    for (Json& floor : *floors) {
        if (!floor.is_object()) continue;
        if (auto openings = floor.find("openings"); openings != floor.end() && openings->is_array()) {
            for (Json& opening : *openings) {
                addMissing(opening, "fit", "stretch");
                Json trim = Json::object();
                for (const char* key : {"frame", "casing", "sill", "casing_profile"}) trim[key] = nullptr;
                addMissing(opening, "trim", std::move(trim));
                addMissing(opening, "depth", nullptr);
            }
        }
        addEmptyListToEach(floor, "items", "materials");
        addEmptyListToEach(floor, "items", "hidden_parts");
        if (auto stairs = floor.find("stairs"); stairs != floor.end() && stairs->is_array()) {
            for (Json& stair : *stairs) addMissing(stair, "asset", nullptr);
        }
        if (auto railings = floor.find("railings"); railings != floor.end() && railings->is_array()) {
            for (Json& railing : *railings) {
                addMissing(railing, "post_asset", nullptr);
                addMissing(railing, "panel_asset", nullptr);
            }
        }
    }
    return {};
}

// Version 8 to 9: a budget with the old automatic texture caps, 2048 and 1024, gets full size for both. Caps the user
// changed are kept.
Status migrateProject8To9(Json& json)
{
    if (!json.is_object()) return {};
    auto budget = json.find("budget");
    if (budget == json.end() || !budget->is_object()) return {};
    const auto isNumber = [&](const char* key, int value) {
        auto it = budget->find(key);
        return it != budget->end() && it->is_number_integer() && it->get<long long>() == value;
    };
    if (isNumber("texture_size", kDefaultTextureSize) && isNumber("small_item_texture_size", kDefaultSmallItemTextureSize)) {
        (*budget)["texture_size"] = nullptr;
        (*budget)["small_item_texture_size"] = nullptr;
    }
    return {};
}

// Version 7 to 8: the project gets the lighting and game budget defaults.
Status migrateProject7To8(Json& json)
{
    if (!json.is_object()) return {};
    addMissing(json, "lighting", lightingToJson(Lighting{}));
    addMissing(json, "budget", budgetToJson(ExportBudget{}));
    return {};
}

// Version 6 to 7: the materials get the deck, foundation, ground, paving, fence and boundary wall defaults.
Status migrateProject6To7(Json& json)
{
    if (!json.is_object()) return {};
    auto materials = json.find("materials");
    if (materials == json.end() || !materials->is_object()) return {};
    const MaterialDefaults defaults;
    for (const Surface surface : {Surface::Deck, Surface::Foundation, Surface::Ground, Surface::Paving, Surface::Fence,
                                  Surface::BoundaryWall}) {
        const std::string key(surfaceName(surface));
        if (materials->contains(key)) continue;
        const auto& value = materialDefault(defaults, surface);
        (*materials)[key] = value ? Json(*value) : Json(nullptr);
    }
    return {};
}

}

// The upgrade steps for plan.json.
std::span<const Migration> planMigrations()
{
    static const std::vector<Migration> steps = {{1, migratePlan1To2}, {2, migratePlan2To3}, {3, migratePlan3To4}, {4, migratePlan4To5}, {5, migratePlan5To6},
                                                  {6, migratePlan6To7}, {7, migratePlan7To8}, {8, migratePlan8To9}, {9, migratePlan9To10}, {10, migratePlan10To11}, {11, migratePlan11To12},
                                                  {12, migratePlan12To13}, {13, migratePlan13To14}, {14, migratePlan14To15}, {15, migratePlan15To16},
                                                  {16, migratePlan16To17}, {17, migratePlan17To18}, {18, migratePlan18To19}};
    return steps;
}

// The upgrade steps for project.json.
std::span<const Migration> projectMigrations()
{
    static const std::vector<Migration> steps = {{1, migrateProject1To2}, {2, migrateProject2To3}, {3, migrateProject3To4}, {4, migrateProject4To5},
                                                  {5, migrateProject5To6}, {6, migrateProject6To7}, {7, migrateProject7To8}, {8, migrateProject8To9}};
    return steps;
}

}
