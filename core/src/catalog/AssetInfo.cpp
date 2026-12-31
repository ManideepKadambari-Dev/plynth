#include "plynth/core/catalog/AssetInfo.h"

#include "../FileIo.h"
#include "MapExtras.h"

#include "plynth/core/IesProfiles.h"
#include "plynth/core/ProjectFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// A problem found while reading info.json, with the JSON pointer of the bad value.
struct ReadProblem {
    std::string where;
    std::string message;
};

bool isLower(char c) { return c >= 'a' && c <= 'z'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Counts characters in UTF-8 text, not bytes.
std::size_t characterCount(std::string_view text)
{
    std::size_t n = 0;
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
    }
    return n;
}

// The object at a JSON pointer, with every key checked against the allowed ones and the required ones present.
const Json& objectAt(const Json& json, const std::string& where, std::initializer_list<const char*> required,
                     std::initializer_list<const char*> optional = {})
{
    if (!json.is_object()) throw ReadProblem{where, "Must be an object."};
    std::set<std::string> known;
    for (const char* key : required) known.insert(key);
    for (const char* key : optional) known.insert(key);
    for (const auto& [key, value] : json.items()) {
        if (!known.count(key)) throw ReadProblem{where + "/" + key, "Unknown field \"" + key + "\"."};
    }
    for (const char* key : required) {
        if (!json.contains(key)) throw ReadProblem{where, std::string("Missing field \"") + key + "\"."};
    }
    return json;
}

// A text field.
std::string textAt(const Json& object, const char* key, const std::string& where)
{
    const Json& value = object.at(key);
    if (!value.is_string()) throw ReadProblem{where + "/" + key, "Must be text."};
    return value.get<std::string>();
}

// A whole number field of at least zero.
long long countAt(const Json& object, const char* key, const std::string& where)
{
    const Json& value = object.at(key);
    if (!value.is_number_integer() || value.get<long long>() < 0) {
        throw ReadProblem{where + "/" + key, "Must be a whole number of at least 0."};
    }
    return value.get<long long>();
}

// A length in metres: finite and not negative.
double lengthAt(const Json& object, const char* key, const std::string& where)
{
    const Json& value = object.at(key);
    if (!value.is_number()) throw ReadProblem{where + "/" + key, "Must be a number."};
    const double v = value.get<double>();
    if (!std::isfinite(v) || v < 0.0) throw ReadProblem{where + "/" + key, "Must be a length of at least 0 metres."};
    return v;
}

// A time field.
SessionTime timeAt(const Json& object, const char* key, const std::string& where)
{
    const std::string text = textAt(object, key, where);
    const auto parsed = parseSessionTime(text);
    if (!parsed) throw ReadProblem{where + "/" + key, "Must be a UTC time such as 2026-11-21T10:00:00Z."};
    return *parsed;
}

// A list of text values.
std::vector<std::string> textListAt(const Json& object, const char* key, const std::string& where)
{
    const Json& list = object.at(key);
    if (!list.is_array()) throw ReadProblem{where + "/" + key, "Must be a list."};
    std::vector<std::string> out;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (!list[i].is_string()) throw ReadProblem{where + "/" + key + "/" + std::to_string(i), "Must be text."};
        out.push_back(list[i].get<std::string>());
    }
    return out;
}

// Turns a failed check into a read problem at a pointer.
void require(const Status& status, const std::string& where)
{
    if (!status.ok()) throw ReadProblem{where, status.message};
}

// Says whether a map file is an image under textures/maps/ or textures/preview/ with a plain relative path.
bool isAssetMapFile(const std::string& file)
{
    const std::string maps = std::string(kAssetMapsFolder) + "/";
    const std::string preview = std::string(kAssetPreviewFolder) + "/";
    if (file.rfind(maps, 0) != 0 && file.rfind(preview, 0) != 0) return false;
    for (const char c : file) {
        if (!isLower(c) && !(c >= 'A' && c <= 'Z') && !isDigit(c) && c != '_' && c != '.' && c != '/' && c != '-') return false;
    }
    std::size_t start = 0;
    while (start <= file.size()) {
        std::size_t end = file.find('/', start);
        if (end == std::string::npos) end = file.size();
        const std::string part = file.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return false;
        start = end + 1;
    }
    const std::size_t dot = file.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string ext = file.substr(dot + 1);
    return ext == "png" || ext == "jpg" || ext == "jpeg";
}

// Reads one map of a material inside an asset.
MaterialMap assetMapAt(const Json& maps, MapChannel channel, const std::string& base)
{
    const std::string name(mapChannelName(channel));
    const std::string where = base + "/" + name;
    if (!maps.contains(name)) throw ReadProblem{base, "Missing field \"" + name + "\"."};
    const Json& json = objectAt(maps.at(name), where, {"file", "from", "detail"});
    MaterialMap map;
    const auto origin = mapOriginFromName(textAt(json, "from", where));
    if (!origin) throw ReadProblem{where + "/from", "Must be file, value, baked or none."};
    map.origin = *origin;
    map.detail = textAt(json, "detail", where);
    const Json& file = json.at("file");
    if (map.origin == MapOrigin::None) {
        const bool required = isBaseMapChannel(channel) && channel != MapChannel::Opacity && channel != MapChannel::Occlusion;
        if (required) throw ReadProblem{where + "/from", "The " + name + " map must have a file."};
        if (!file.is_null()) throw ReadProblem{where + "/file", "A map with origin none has no file."};
        return map;
    }
    if (!file.is_string()) throw ReadProblem{where + "/file", "Must be the path of the map file."};
    map.file = file.get<std::string>();
    if (!isAssetMapFile(map.file)) {
        throw ReadProblem{where + "/file", "Must be an image in textures/maps/ or textures/preview/."};
    }
    return map;
}

// Reads the six maps of one set.
MaterialMaps assetMapsAt(const Json& json, const std::string& base)
{
    objectAt(json, base, {"base_color", "normal", "roughness", "metallic", "opacity", "occlusion"},
             {"emission", "height", "specular", "specular_tint", "transmission", "subsurface", "subsurface_radius",
              "sheen", "sheen_tint", "sheen_roughness", "coat", "coat_roughness", "coat_normal"});
    MaterialMaps maps;
    for (const MapChannel channel : allMapChannels()) materialMap(maps, channel) = assetMapAt(json, channel, base);
    for (const MapChannel channel : extraMapChannels()) {
        if (json.contains(std::string(mapChannelName(channel)))) materialMap(maps, channel) = assetMapAt(json, channel, base);
    }
    return maps;
}

// One map as it is written to info.json.
Json assetMapToJson(const MaterialMap& map)
{
    return Json{{"file", map.file.empty() ? Json(nullptr) : Json(map.file)},
                {"from", std::string(mapOriginName(map.origin))},
                {"detail", map.detail}};
}

// The six maps of one set as written to info.json.
Json assetMapsToJson(const MaterialMaps& maps)
{
    Json json = Json::object();
    for (const MapChannel channel : allMapChannels()) json[std::string(mapChannelName(channel))] = assetMapToJson(materialMap(maps, channel));
    for (const MapChannel channel : extraMapChannels()) {
        const MaterialMap& map = materialMap(maps, channel);
        if (map.origin != MapOrigin::None) json[std::string(mapChannelName(channel))] = assetMapToJson(map);
    }
    return json;
}

// A list of three numbers.
std::array<double, 3> tripleAt(const Json& object, const char* key, const std::string& where)
{
    const Json& list = object.at(key);
    if (!list.is_array() || list.size() != 3) throw ReadProblem{where + "/" + key, "Must be a list of three numbers."};
    std::array<double, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!list[i].is_number()) throw ReadProblem{where + "/" + key + "/" + std::to_string(i), "Must be a number."};
        out[i] = list[i].get<double>();
    }
    return out;
}

// A number field.
double numberAt(const Json& object, const char* key, const std::string& where)
{
    const Json& value = object.at(key);
    if (!value.is_number()) throw ReadProblem{where + "/" + key, "Must be a number."};
    return value.get<double>();
}

// Reads the light of an asset and checks it.
AssetLight lightFromJson(const Json& json, const std::string& where)
{
    const Json& entry = objectAt(json, where, {"type"},
                                 {"colour", "power", "angle", "width", "height", "offset", "facing", "radius", "length",
                                  "bulb_slots", "ies", "ies_brightness"});
    AssetLight light;
    light.type = textAt(entry, "type", where);
    if (entry.contains("colour")) light.colour = tripleAt(entry, "colour", where);
    if (entry.contains("power")) light.power = numberAt(entry, "power", where);
    if (entry.contains("angle")) light.angle = numberAt(entry, "angle", where);
    if (entry.contains("width")) light.width = numberAt(entry, "width", where);
    if (entry.contains("height")) light.height = numberAt(entry, "height", where);
    if (entry.contains("offset")) light.offset = tripleAt(entry, "offset", where);
    if (entry.contains("facing")) light.facing = tripleAt(entry, "facing", where);
    if (entry.contains("radius")) light.radius = numberAt(entry, "radius", where);
    if (entry.contains("length")) light.length = numberAt(entry, "length", where);
    if (entry.contains("bulb_slots")) light.bulbSlots = textListAt(entry, "bulb_slots", where);
    if (entry.contains("ies")) light.ies = textAt(entry, "ies", where);
    if (entry.contains("ies_brightness")) {
        if (!entry.at("ies_brightness").is_boolean()) throw ReadProblem{where + "/ies_brightness", "Must be true or false."};
        light.iesBrightness = entry.at("ies_brightness").get<bool>();
    }
    require(checkAssetLight(light), where);
    return light;
}

// Reads the glows of an asset and checks them.
std::vector<AssetGlow> glowsFromJson(const Json& json, const std::string& where)
{
    if (!json.is_array()) throw ReadProblem{where, "Must be a list."};
    std::vector<AssetGlow> glows;
    for (std::size_t i = 0; i < json.size(); ++i) {
        const std::string at = where + "/" + std::to_string(i);
        const Json& entry = objectAt(json[i], at, {"slot"}, {"colour", "strength"});
        AssetGlow glow;
        glow.slot = textAt(entry, "slot", at);
        if (entry.contains("colour")) glow.colour = tripleAt(entry, "colour", at);
        if (entry.contains("strength")) glow.strength = numberAt(entry, "strength", at);
        glows.push_back(std::move(glow));
    }
    require(checkAssetGlows(glows), where);
    return glows;
}

// Reads the measured pieces of an asset and checks them.
std::vector<AssetMaterialPieces> piecesFromJson(const Json& json, const std::string& where)
{
    if (!json.is_array()) throw ReadProblem{where, "Must be a list."};
    std::vector<AssetMaterialPieces> out;
    for (std::size_t i = 0; i < json.size(); ++i) {
        const std::string at = where + "/" + std::to_string(i);
        const Json& entry = objectAt(json[i], at, {"material", "pieces"});
        AssetMaterialPieces material;
        material.material = textAt(entry, "material", at);
        const Json& list = entry.at("pieces");
        if (!list.is_array()) throw ReadProblem{at + "/pieces", "Must be a list."};
        for (std::size_t k = 0; k < list.size(); ++k) {
            const std::string pieceAt = at + "/pieces/" + std::to_string(k);
            const Json& p = objectAt(list[k], pieceAt, {"centre", "size", "area"});
            AssetPiece piece;
            piece.centre = tripleAt(p, "centre", pieceAt);
            piece.size = tripleAt(p, "size", pieceAt);
            piece.area = numberAt(p, "area", pieceAt);
            material.pieces.push_back(piece);
        }
        out.push_back(std::move(material));
    }
    require(checkAssetPieces(out), where);
    return out;
}

// Turns the light of an asset into its info.json form.
Json lightToJson(const AssetLight& light)
{
    Json json = Json::object();
    json["type"] = light.type;
    json["colour"] = Json::array({light.colour[0], light.colour[1], light.colour[2]});
    json["power"] = light.power;
    json["angle"] = light.angle;
    json["width"] = light.width;
    json["height"] = light.height;
    json["offset"] = Json::array({light.offset[0], light.offset[1], light.offset[2]});
    json["facing"] = Json::array({light.facing[0], light.facing[1], light.facing[2]});
    if (light.radius > 0.0) json["radius"] = light.radius;
    if (light.length > 0.0) json["length"] = light.length;
    json["bulb_slots"] = light.bulbSlots;
    if (light.ies) json["ies"] = *light.ies;
    if (light.iesBrightness) json["ies_brightness"] = true;
    return json;
}

// Turns the glows of an asset into their info.json form.
Json glowsToJson(const std::vector<AssetGlow>& glows)
{
    Json list = Json::array();
    for (const AssetGlow& glow : glows) {
        Json entry = Json::object();
        entry["slot"] = glow.slot;
        if (glow.colour) entry["colour"] = Json::array({(*glow.colour)[0], (*glow.colour)[1], (*glow.colour)[2]});
        if (glow.strength) entry["strength"] = *glow.strength;
        list.push_back(std::move(entry));
    }
    return list;
}

// Reads the checked fields of info.json into an AssetInfo.
AssetInfo parseInfo(const Json& json, std::string_view folderName)
{
    objectAt(json, "", {"format", "version", "id", "name", "categories", "tags", "license", "source", "size",
                        "triangles", "objects", "materials", "textures", "blend", "thumbnail", "cleanup"},
              {"material_maps", "supports", "author", "parts", "light", "lights", "glows", "pieces", "collision_hulls",
               "source_notes", "mount", "true_glow"});
    if (!json.at("format").is_string() || json.at("format").get<std::string>() != kAssetInfoFormat) {
        throw ReadProblem{"/format", "This is not a Plynth asset file."};
    }
    if (!json.at("version").is_number_integer()) throw ReadProblem{"/version", "The version must be a whole number."};
    const long long version = json.at("version").get<long long>();
    if (version > kAssetInfoVersion) {
        throw ReadProblem{"/version", "UNSUPPORTED"};
    }
    if (version < kAssetInfoVersion) throw ReadProblem{"/version", "The version is not valid."};

    AssetInfo info;
    info.id = textAt(json, "id", "");
    require(checkCatalogId(info.id), "/id");
    if (!folderName.empty() && info.id != folderName) {
        throw ReadProblem{"/id", "The id \"" + info.id + "\" differs from the folder name \"" + std::string(folderName) + "\"."};
    }
    info.name = textAt(json, "name", "");
    require(checkCatalogName(info.name), "/name");

    info.categories = textListAt(json, "categories", "");
    std::set<std::string> seen;
    for (std::size_t i = 0; i < info.categories.size(); ++i) {
        require(checkCatalogId(info.categories[i]), "/categories/" + std::to_string(i));
        if (!seen.insert(info.categories[i]).second) {
            throw ReadProblem{"/categories/" + std::to_string(i), "The category is listed twice."};
        }
    }
    info.tags = textListAt(json, "tags", "");
    seen.clear();
    for (std::size_t i = 0; i < info.tags.size(); ++i) {
        require(checkTag(info.tags[i]), "/tags/" + std::to_string(i));
        if (!seen.insert(info.tags[i]).second) throw ReadProblem{"/tags/" + std::to_string(i), "The tag is listed twice."};
    }
    info.license = textAt(json, "license", "");
    require(checkCatalogId(info.license), "/license");
    if (json.contains("author") && !json.at("author").is_null()) {
        info.author = textAt(json, "author", "");
        require(checkAuthor(info.author), "/author");
    }

    const Json& source = objectAt(json.at("source"), "/source", {"kind", "reference", "imported_at"});
    info.source.kind = textAt(source, "kind", "/source");
    require(checkCatalogId(info.source.kind), "/source/kind");
    info.source.reference = textAt(source, "reference", "/source");
    info.source.importedAt = timeAt(source, "imported_at", "/source");

    const Json& size = objectAt(json.at("size"), "/size", {"width", "depth", "height"});
    info.size.width = lengthAt(size, "width", "/size");
    info.size.depth = lengthAt(size, "depth", "/size");
    info.size.height = lengthAt(size, "height", "/size");

    info.triangles = countAt(json, "triangles", "");
    info.objects = static_cast<int>(countAt(json, "objects", ""));
    info.materials = textListAt(json, "materials", "");
    info.textures = textListAt(json, "textures", "");
    if (json.contains("material_maps")) {
        const Json& list = json.at("material_maps");
        if (!list.is_array()) throw ReadProblem{"/material_maps", "Must be a list."};
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string where = "/material_maps/" + std::to_string(i);
            const Json& entry = objectAt(list[i], where, {"name", "maps", "preview_maps"}, {"uv_map", "surface", "not_exact", "two_sided", "alpha_mode", "alpha_cutoff"});
            AssetMaterial material;
            material.name = textAt(entry, "name", where);
            if (material.name.empty()) throw ReadProblem{where + "/name", "The name is empty."};
            material.maps = assetMapsAt(entry.at("maps"), where + "/maps");
            material.previewMaps = assetMapsAt(entry.at("preview_maps"), where + "/preview_maps");
            if (entry.contains("uv_map") && !entry.at("uv_map").is_null()) material.uvMap = textAt(entry, "uv_map", where);
            if (entry.contains("surface")) {
                if (const auto problem = mapextras::surfaceFromJson(entry.at("surface"), where + "/surface", material.maps)) {
                    throw ReadProblem{problem->where, problem->message};
                }
            }
            if (entry.contains("not_exact")) {
                if (const auto problem = mapextras::notExactFromJson(entry.at("not_exact"), where + "/not_exact", material.notExact)) {
                    throw ReadProblem{problem->where, problem->message};
                }
            }
            if (const auto problem = mapextras::sourceSurfaceFromJson(entry, where, material.source)) {
                throw ReadProblem{problem->where, problem->message};
            }
            info.materialMaps.push_back(std::move(material));
        }
    }
    if (json.contains("parts")) {
        const Json& list = json.at("parts");
        if (!list.is_array()) throw ReadProblem{"/parts", "Must be a list."};
        std::vector<AssetPart> parts;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string where = "/parts/" + std::to_string(i);
            const Json& entry = objectAt(list[i], where, {"name", "materials", "triangles"});
            AssetPart part;
            part.name = textAt(entry, "name", where);
            part.materials = textListAt(entry, "materials", where);
            part.triangles = countAt(entry, "triangles", where);
            parts.push_back(std::move(part));
        }
        require(checkAssetParts(parts), "/parts");
        info.parts = std::move(parts);
    }
    // "light" is the one light of files written before issue 291.
    if (json.contains("light") && json.contains("lights")) throw ReadProblem{"/light", "Give \"light\" or \"lights\", not both."};
    if (json.contains("light")) info.lights = {lightFromJson(json.at("light"), "/light")};
    if (json.contains("lights")) {
        const Json& list = json.at("lights");
        if (!list.is_array()) throw ReadProblem{"/lights", "Must be a list."};
        for (std::size_t i = 0; i < list.size(); ++i) info.lights.push_back(lightFromJson(list[i], "/lights/" + std::to_string(i)));
    }
    if (json.contains("glows")) info.glows = glowsFromJson(json.at("glows"), "/glows");
    if (json.contains("pieces")) info.pieces = piecesFromJson(json.at("pieces"), "/pieces");
    if (json.contains("mount")) {
        AssetMount mount;
        if (const Status s = mountFromJson(json.at("mount"), "/mount", mount); !s.ok()) throw ReadProblem{s.where, s.message};
        info.mount = std::move(mount);
    }
    if (json.contains("true_glow")) {
        if (!json.at("true_glow").is_boolean()) throw ReadProblem{"/true_glow", "This must be true or false."};
        info.trueGlow = json.at("true_glow").get<bool>();
    }
    if (json.contains("collision_hulls")) info.collisionHulls = static_cast<int>(countAt(json, "collision_hulls", ""));
    if (json.contains("source_notes")) {
        AssetSourceNotes notes;
        std::string badKey;
        std::string message;
        if (!sourceNotesFromJson(json.at("source_notes"), notes, badKey, message)) {
            throw ReadProblem{"/source_notes" + (badKey.empty() ? std::string() : "/" + badKey), message};
        }
        info.sourceNotes = std::move(notes);
    }
    if (json.contains("supports")) {
        const auto supports = assetSupportsFromJson(json.at("supports"));
        if (!supports) throw ReadProblem{"/supports", "The supports are not a valid list of flat places."};
        info.supports = *supports;
    }

    const Json& blend = objectAt(json.at("blend"), "/blend", {"file", "bytes", "modified"});
    if (textAt(blend, "file", "/blend") != kAssetBlendFileName) {
        throw ReadProblem{"/blend/file", "Must be \"asset.blend\"."};
    }
    info.blendBytes = countAt(blend, "bytes", "/blend");
    info.blendModified = timeAt(blend, "modified", "/blend");

    const Json& thumb = objectAt(json.at("thumbnail"), "/thumbnail", {"file", "error", "engine", "rendered_at"});
    const Json& file = thumb.at("file");
    if (!file.is_null()) {
        if (!file.is_string() || file.get<std::string>() != kAssetThumbFileName) {
            throw ReadProblem{"/thumbnail/file", "Must be \"thumb.png\" or null."};
        }
        info.thumbnail.rendered = true;
    }
    const Json& error = thumb.at("error");
    if (!error.is_null()) {
        if (!error.is_string()) throw ReadProblem{"/thumbnail/error", "Must be text or null."};
        info.thumbnail.error = error.get<std::string>();
    }
    const Json& engine = thumb.at("engine");
    if (!engine.is_null()) {
        if (!engine.is_string() || (engine.get<std::string>() != "eevee" && engine.get<std::string>() != "cycles")) {
            throw ReadProblem{"/thumbnail/engine", "Must be \"eevee\", \"cycles\" or null."};
        }
        info.thumbnail.engine = engine.get<std::string>();
    }
    if (!thumb.at("rendered_at").is_null()) info.thumbnail.renderedAt = timeAt(thumb, "rendered_at", "/thumbnail");

    const Json& cleanup = objectAt(json.at("cleanup"), "/cleanup", {"blender_version", "warnings"});
    info.blenderVersion = textAt(cleanup, "blender_version", "/cleanup");
    const Json& warnings = cleanup.at("warnings");
    if (!warnings.is_array()) throw ReadProblem{"/cleanup/warnings", "Must be a list."};
    for (std::size_t i = 0; i < warnings.size(); ++i) {
        const std::string where = "/cleanup/warnings/" + std::to_string(i);
        const Json& w = objectAt(warnings[i], where, {"code", "message"});
        info.warnings.push_back({textAt(w, "code", where), textAt(w, "message", where)});
    }
    return info;
}

}

// Reads and checks info.json.
AssetInfoRead readAssetInfo(const fs::path& file, std::string_view folderName)
{
    AssetInfoRead result;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const Json json = Json::parse(buffer.str(), nullptr, false);
    if (json.is_discarded()) {
        result.status = fail(ErrorCode::BadFile, "The file " + pathToUtf8(file.filename()) + " is not valid JSON.");
        return result;
    }
    try {
        result.info = parseInfo(json, folderName);
    } catch (const ReadProblem& problem) {
        if (problem.message == "UNSUPPORTED") {
            result.status = fail(ErrorCode::UnsupportedVersion,
                                 "The file " + pathToUtf8(file.filename()) + " was written by a newer Plynth.", problem.where);
        } else {
            result.status = fail(ErrorCode::BadFile, pathToUtf8(file.filename()) + ": " + problem.message, problem.where);
        }
    } catch (const Json::exception& e) {
        result.status = fail(ErrorCode::BadFile, pathToUtf8(file.filename()) + ": " + e.what());
    }
    return result;
}

// Says whether every side of a size is above zero.
bool isMeasured(const AssetSize& size)
{
    return std::isfinite(size.width) && std::isfinite(size.depth) && std::isfinite(size.height) && size.width > 0.0
        && size.depth > 0.0 && size.height > 0.0;
}

// Says whether every material of the asset has its maps.
bool hasMaterialMaps(const AssetInfo& info)
{
    if (info.materialMaps.size() != info.materials.size()) return false;
    for (std::size_t i = 0; i < info.materials.size(); ++i) {
        if (info.materialMaps[i].name != info.materials[i]) return false;
    }
    return true;
}

// Checks the names of a list of parts.
Status checkAssetParts(const std::vector<AssetPart>& parts)
{
    std::set<std::string> seen;
    for (const AssetPart& part : parts) {
        bool plain = !part.name.empty() && isLower(part.name.front());
        for (const char c : part.name) plain = plain && (isLower(c) || isDigit(c) || c == '_');
        if (!plain) {
            return fail(ErrorCode::BadFile, "The part name \"" + part.name + "\" must be lower case letters, digits and underscores, starting with a letter.");
        }
        if (!seen.insert(part.name).second) return fail(ErrorCode::BadFile, "The part \"" + part.name + "\" is listed twice.");
    }
    return {};
}

// Writes info.json through a temporary file and a rename.
Status writeAssetInfo(const fs::path& file, const AssetInfo& info)
{
    Json json = Json::object();
    json["format"] = std::string(kAssetInfoFormat);
    json["version"] = kAssetInfoVersion;
    json["id"] = info.id;
    json["name"] = info.name;
    json["categories"] = info.categories;
    json["tags"] = info.tags;
    json["license"] = info.license;
    if (!info.author.empty()) json["author"] = info.author;
    json["source"] = Json{{"kind", info.source.kind},
                          {"reference", info.source.reference},
                          {"imported_at", formatSessionTime(info.source.importedAt)}};
    json["size"] = Json{{"width", info.size.width}, {"depth", info.size.depth}, {"height", info.size.height}};
    json["triangles"] = info.triangles;
    json["objects"] = info.objects;
    json["materials"] = info.materials;
    Json materialMaps = Json::array();
    for (const AssetMaterial& m : info.materialMaps) {
        Json entry = Json{{"name", m.name}, {"maps", assetMapsToJson(m.maps)}, {"preview_maps", assetMapsToJson(m.previewMaps)}};
        if (!m.uvMap.empty()) entry["uv_map"] = m.uvMap;
        if (Json surface = mapextras::surfaceToJson(m.maps); !surface.is_null()) entry["surface"] = std::move(surface);
        if (!m.notExact.empty()) entry["not_exact"] = m.notExact;
        mapextras::addSourceSurface(entry, m.source);
        materialMaps.push_back(std::move(entry));
    }
    json["material_maps"] = std::move(materialMaps);
    if (info.supports) json["supports"] = assetSupportsToJson(*info.supports);
    if (!info.lights.empty()) {
        Json lights = Json::array();
        for (const AssetLight& light : info.lights) lights.push_back(lightToJson(light));
        json["lights"] = std::move(lights);
    }
    if (!info.glows.empty()) json["glows"] = glowsToJson(info.glows);
    if (info.pieces) {
        Json pieces = Json::array();
        for (const AssetMaterialPieces& m : *info.pieces) {
            Json list = Json::array();
            for (const AssetPiece& p : m.pieces) {
                list.push_back(Json{{"centre", Json::array({p.centre[0], p.centre[1], p.centre[2]})},
                                    {"size", Json::array({p.size[0], p.size[1], p.size[2]})},
                                    {"area", p.area}});
            }
            pieces.push_back(Json{{"material", m.material}, {"pieces", std::move(list)}});
        }
        json["pieces"] = std::move(pieces);
    }
    if (info.mount) json["mount"] = mountToJson(*info.mount);
    if (info.trueGlow) json["true_glow"] = true;
    if (info.collisionHulls > 0) json["collision_hulls"] = info.collisionHulls;
    if (info.sourceNotes) json["source_notes"] = sourceNotesToJson(*info.sourceNotes);
    if (info.parts) {
        Json parts = Json::array();
        for (const AssetPart& p : *info.parts) parts.push_back(Json{{"name", p.name}, {"materials", p.materials}, {"triangles", p.triangles}});
        json["parts"] = std::move(parts);
    }
    json["textures"] = info.textures;
    json["blend"] = Json{{"file", std::string(kAssetBlendFileName)},
                         {"bytes", info.blendBytes},
                         {"modified", formatSessionTime(info.blendModified)}};
    const bool timed = info.thumbnail.rendered || info.thumbnail.renderedAt.time_since_epoch().count() != 0;
    json["thumbnail"] = Json{
        {"file", info.thumbnail.rendered ? Json(std::string(kAssetThumbFileName)) : Json(nullptr)},
        {"error", info.thumbnail.error.empty() ? Json(nullptr) : Json(info.thumbnail.error)},
        {"engine", info.thumbnail.engine.empty() ? Json(nullptr) : Json(info.thumbnail.engine)},
        {"rendered_at", timed ? Json(formatSessionTime(info.thumbnail.renderedAt)) : Json(nullptr)}};
    Json warnings = Json::array();
    for (const BlenderWarning& w : info.warnings) warnings.push_back(Json{{"code", w.code}, {"message", w.message}});
    json["cleanup"] = Json{{"blender_version", info.blenderVersion}, {"warnings", std::move(warnings)}};

    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    return fileio::writeAtomic(file, json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
}

// Checks an asset, category or room type id.
Status checkCatalogId(std::string_view id)
{
    const std::string quoted = "\"" + std::string(id) + "\"";
    if (id.empty()) return fail(ErrorCode::InvalidValue, "The id is empty.");
    if (id.size() > kMaxAssetIdLength) {
        return fail(ErrorCode::InvalidValue, "The id " + quoted + " is longer than " + std::to_string(kMaxAssetIdLength) + " characters.");
    }
    if (!isLower(id.front())) return fail(ErrorCode::InvalidValue, "The id " + quoted + " must start with a lower case letter.");
    for (const char c : id) {
        if (!isLower(c) && !isDigit(c) && c != '_') {
            return fail(ErrorCode::InvalidValue,
                        "The id " + quoted + " may only use lower case letters a to z, digits and \"_\".");
        }
    }
    return {};
}

// Checks a tag.
Status checkTag(std::string_view tag)
{
    const std::string quoted = "\"" + std::string(tag) + "\"";
    if (tag.empty()) return fail(ErrorCode::InvalidValue, "A tag is empty.");
    if (tag.size() > kMaxTagLength) {
        return fail(ErrorCode::InvalidValue, "The tag " + quoted + " is longer than " + std::to_string(kMaxTagLength) + " characters.");
    }
    if (!isLower(tag.front()) && !isDigit(tag.front())) {
        return fail(ErrorCode::InvalidValue, "The tag " + quoted + " must start with a lower case letter or a digit.");
    }
    for (const char c : tag) {
        if (!isLower(c) && !isDigit(c) && c != '_' && c != '-') {
            return fail(ErrorCode::InvalidValue,
                        "The tag " + quoted + " may only use lower case letters a to z, digits, \"_\" and \"-\".");
        }
    }
    return {};
}

// Checks a name.
Status checkCatalogName(std::string_view name)
{
    const bool blank = std::all_of(name.begin(), name.end(), [](char c) { return c == ' ' || c == '\t'; });
    if (name.empty() || blank) return fail(ErrorCode::InvalidValue, "The name is empty.");
    if (characterCount(name) > kMaxAssetNameLength) {
        return fail(ErrorCode::InvalidValue, "The name is longer than " + std::to_string(kMaxAssetNameLength) + " characters.");
    }
    return {};
}

// Checks the length of an author and that it is one line.
Status checkAuthor(std::string_view author)
{
    if (std::any_of(author.begin(), author.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; })) {
        return fail(ErrorCode::InvalidValue, "The author may not hold line breaks or other control characters.");
    }
    if (characterCount(author) > kMaxAuthorLength) {
        return fail(ErrorCode::InvalidValue, "The author is longer than " + std::to_string(kMaxAuthorLength) + " characters.");
    }
    return {};
}

namespace {

// Reads the next UTF-8 character of text at pos. A broken sequence gives 0xFFFD and moves one byte.
char32_t nextCodePoint(std::string_view text, std::size_t& pos)
{
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned char lead = byte(pos);
    int extra = 0;
    char32_t cp = lead;
    if (lead >= 0xF0 && lead <= 0xF4) { extra = 3; cp = lead & 0x07; }
    else if (lead >= 0xE0 && lead < 0xF0) { extra = 2; cp = lead & 0x0F; }
    else if (lead >= 0xC2 && lead < 0xE0) { extra = 1; cp = lead & 0x1F; }
    else if (lead >= 0x80) { ++pos; return 0xFFFD; }
    if (extra > 0 && pos + static_cast<std::size_t>(extra) >= text.size()) { ++pos; return 0xFFFD; }
    for (int i = 1; i <= extra; ++i) {
        if ((byte(pos + i) & 0xC0) != 0x80) { ++pos; return 0xFFFD; }
        cp = (cp << 6) | (byte(pos + i) & 0x3F);
    }
    pos += static_cast<std::size_t>(extra) + 1;
    return cp;
}

// The plain letters a Latin letter with an accent stands for, or an empty string when there is none.
std::string plainLetters(char32_t cp)
{
    static const std::string_view latin1Upper = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTs";
    static const std::string_view latin1Lower = "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
    static const std::string_view extendedA =
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    if (cp == 0xC6 || cp == 0xE6) return "ae";
    if (cp == 0xDF) return "ss";
    if (cp == 0xDE || cp == 0xFE) return "th";
    if (cp >= 0xC0 && cp <= 0xDF) {
        const char c = latin1Upper[cp - 0xC0];
        return c == '*' ? std::string() : std::string(1, c);
    }
    if (cp >= 0xE0 && cp <= 0xFF) {
        const char c = latin1Lower[cp - 0xE0];
        return c == '/' ? std::string() : std::string(1, c);
    }
    if (cp >= 0x100 && cp < 0x100 + extendedA.size()) return std::string(1, extendedA[cp - 0x100]);
    return {};
}

}

// Makes an id from text.
std::string catalogIdFromName(std::string_view text, std::string_view kind)
{
    std::string id;
    bool pendingSeparator = false;
    bool nonAscii = false;
    const auto addLetter = [&](char c) {
        if (pendingSeparator && !id.empty()) id.push_back('_');
        pendingSeparator = false;
        id.push_back(c);
    };
    for (std::size_t pos = 0; pos < text.size();) {
        const char32_t cp = nextCodePoint(text, pos);
        if (cp >= 0x80) nonAscii = true;
        if (cp < 0x80) {
            char c = static_cast<char>(cp);
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            if (isLower(c) || isDigit(c)) addLetter(c);
            else pendingSeparator = true;
            continue;
        }
        const std::string plain = plainLetters(cp);
        if (plain.empty()) pendingSeparator = true;
        else for (const char c : plain) addLetter(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    }
    if (id.empty()) {
        if (!nonAscii) return std::string(kind);
        std::uint32_t hash = 2166136261u;
        for (const char raw : text) hash = (hash ^ static_cast<unsigned char>(raw)) * 16777619u;
        char digits[16];
        std::snprintf(digits, sizeof digits, "_%08x", static_cast<unsigned>(hash));
        return std::string(kind) + digits;
    }
    if (isDigit(id.front())) id = "a_" + id;
    if (id.size() > kMaxAssetIdLength) id.resize(kMaxAssetIdLength);
    while (!id.empty() && id.back() == '_') id.pop_back();
    return id.empty() ? std::string(kind) : id;
}

// Makes an id that is not taken.
std::string uniqueCatalogId(const std::string& base, const std::function<bool(std::string_view)>& taken)
{
    if (!taken(base)) return base;
    for (int n = 2;; ++n) {
        const std::string suffix = "_" + std::to_string(n);
        std::string stem = base;
        if (stem.size() + suffix.size() > kMaxAssetIdLength) stem.resize(kMaxAssetIdLength - suffix.size());
        const std::string candidate = stem + suffix;
        if (!taken(candidate)) return candidate;
    }
}

}
