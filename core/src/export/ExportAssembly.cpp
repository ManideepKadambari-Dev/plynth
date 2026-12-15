#include "plynth/core/ExportAssembly.h"

#include "../FileIo.h"
#include "../NewerFile.h"

#include "plynth/core/ExportGroups.h"
#include "plynth/core/Exporter.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Rounds to a micrometre, so a file written twice is the same text.
double rounded(double value)
{
    return std::round(value * 1e6) / 1e6;
}

// A list of three numbers.
Json xyz(const Vec3& v)
{
    return Json::array({rounded(v.x), rounded(v.y), rounded(v.z)});
}

// A list of numbers.
Json numbers(const std::vector<double>& values)
{
    Json list = Json::array();
    for (const double v : values) list.push_back(rounded(v));
    return list;
}

// A transform in its file form.
Json transformToJson(const AssemblyTransform& t)
{
    Json json = Json::object();
    json["location"] = xyz(t.location);
    json["rotation_z_degrees"] = rounded(t.rotationZDegrees);
    if (t.rotation) json["rotation"] = xyz(*t.rotation);
    json["scale"] = xyz(t.scale);
    return json;
}

// A problem found while reading: the JSON pointer and what is wrong. Thrown inside the reader only.
struct Problem {
    std::string where;
    std::string message;
};

// The member of an object, or a problem when it is missing.
const Json& member(const Json& object, const char* key, const std::string& where)
{
    if (!object.is_object()) throw Problem{where, "Must be an object."};
    const auto it = object.find(key);
    if (it == object.end()) throw Problem{where + "/" + key, "This field is missing."};
    return *it;
}

// Refuses a field that is not in the list.
void onlyFields(const Json& object, std::initializer_list<const char*> names, const std::string& where)
{
    if (!object.is_object()) throw Problem{where, "Must be an object."};
    for (const auto& [key, value] : object.items()) {
        (void)value;
        if (std::none_of(names.begin(), names.end(), [&](const char* name) { return key == name; })) {
            throw Problem{where + "/" + key, "Unknown field."};
        }
    }
}

// Text, possibly empty.
std::string textOf(const Json& object, const char* key, const std::string& where)
{
    const Json& v = member(object, key, where);
    if (!v.is_string()) throw Problem{where + "/" + key, "Must be text."};
    return v.get<std::string>();
}

// Text that is not empty.
std::string nameOf(const Json& object, const char* key, const std::string& where)
{
    std::string text = textOf(object, key, where);
    if (text.empty()) throw Problem{where + "/" + key, "Must not be empty."};
    return text;
}

// Text or null; null reads as empty.
std::string textOrNull(const Json& object, const char* key, const std::string& where)
{
    const Json& v = member(object, key, where);
    if (v.is_null()) return {};
    if (!v.is_string() || v.get<std::string>().empty()) throw Problem{where + "/" + key, "Must be text that is not empty, or null."};
    return v.get<std::string>();
}

// True or false.
bool flagOf(const Json& object, const char* key, const std::string& where)
{
    const Json& v = member(object, key, where);
    if (!v.is_boolean()) throw Problem{where + "/" + key, "Must be true or false."};
    return v.get<bool>();
}

// A number.
double numberOf(const Json& object, const char* key, const std::string& where)
{
    const Json& v = member(object, key, where);
    if (!v.is_number()) throw Problem{where + "/" + key, "Must be a number."};
    return v.get<double>();
}

// A number that is not below zero.
double distanceOf(const Json& object, const char* key, const std::string& where)
{
    const double v = numberOf(object, key, where);
    if (v < 0.0) throw Problem{where + "/" + key, "Must not be below zero."};
    return v;
}

// A list of numbers.
std::vector<double> numberList(const Json& object, const char* key, const std::string& where)
{
    const Json& v = member(object, key, where);
    if (!v.is_array()) throw Problem{where + "/" + key, "Must be a list of numbers."};
    std::vector<double> out;
    for (const Json& n : v) {
        if (!n.is_number()) throw Problem{where + "/" + key, "Must be a list of numbers."};
        out.push_back(n.get<double>());
    }
    return out;
}

// A list of text.
std::vector<std::string> textList(const Json& object, const char* key, const std::string& where)
{
    const Json& v = member(object, key, where);
    if (!v.is_array()) throw Problem{where + "/" + key, "Must be a list of text."};
    std::vector<std::string> out;
    for (const Json& t : v) {
        if (!t.is_string()) throw Problem{where + "/" + key, "Must be a list of text."};
        out.push_back(t.get<std::string>());
    }
    return out;
}

// Three numbers.
Vec3 vec3Of(const Json& value, const std::string& where)
{
    if (!value.is_array() || value.size() != 3) throw Problem{where, "Must be three numbers."};
    for (const Json& n : value) {
        if (!n.is_number()) throw Problem{where, "Must be three numbers."};
    }
    return {value[0].get<double>(), value[1].get<double>(), value[2].get<double>()};
}

// Three numbers in a field.
Vec3 vec3Field(const Json& object, const char* key, const std::string& where)
{
    return vec3Of(member(object, key, where), where + "/" + key);
}

// 40 lower case hex digits.
std::string hashOf(const Json& object, const std::string& where)
{
    const std::string hash = textOf(object, "hash", where);
    const bool good = hash.size() == 40 && std::all_of(hash.begin(), hash.end(), [](char c) {
                          return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                      });
    if (!good) throw Problem{where + "/hash", "Must be 40 lower case hex digits."};
    return hash;
}

// A transform.
AssemblyTransform transformOf(const Json& json, const std::string& where)
{
    onlyFields(json, {"location", "rotation_z_degrees", "rotation", "scale"}, where);
    AssemblyTransform t;
    t.location = vec3Field(json, "location", where);
    t.rotationZDegrees = numberOf(json, "rotation_z_degrees", where);
    if (json.contains("rotation")) t.rotation = vec3Field(json, "rotation", where);
    t.scale = vec3Field(json, "scale", where);
    return t;
}

// One instance of an instanced component.
AssemblyInstance instanceOf(const Json& json, const std::string& where)
{
    onlyFields(json, {"transform", "custom_data"}, where);
    AssemblyInstance instance;
    instance.transform = transformOf(member(json, "transform", where), where + "/transform");
    if (json.contains("custom_data")) instance.customData = numberList(json, "custom_data", where);
    return instance;
}

// The group of a component: shell, openings or props, or one of the shell's halves (shell_inside, shell_outside) or the
// outside only version (exterior).
std::string groupOf(const Json& json, const std::string& where, bool required)
{
    if (!json.contains("group")) {
        if (required) throw Problem{where + "/group", "This field is missing."};
        return {};
    }
    const std::string group = textOf(json, "group", where);
    if (group != kSendShell && group != kSendOpenings && group != kSendProps && group != "shell_inside" && group != "shell_outside" &&
        group != "exterior") {
        throw Problem{where + "/group", "Must be shell, shell_inside, shell_outside, openings, props or exterior."};
    }
    return group;
}

// One mesh entry.
AssemblyMesh meshOf(const Json& json, const std::string& where)
{
    onlyFields(json, {"id", "role", "file", "asset", "folder", "hash", "changed", "translucent", "slots", "collision"}, where);
    AssemblyMesh mesh;
    mesh.id = nameOf(json, "id", where);
    const auto role = assemblyMeshRoleFromName(textOf(json, "role", where));
    if (!role) throw Problem{where + "/role", "Must be shell, part, opening, kit, library, far or exterior."};
    mesh.role = *role;
    mesh.file = nameOf(json, "file", where);
    mesh.asset = nameOf(json, "asset", where);
    mesh.folder = nameOf(json, "folder", where);
    mesh.hash = hashOf(json, where);
    mesh.changed = flagOf(json, "changed", where);
    mesh.translucent = flagOf(json, "translucent", where);
    mesh.slotNames = textList(json, "slots", where);
    const auto collision = assemblyCollisionFromName(textOf(json, "collision", where));
    if (!collision) throw Problem{where + "/collision", "Must be ucx, box, convex or none."};
    mesh.collision = *collision;
    return mesh;
}

// One component entry, with the fields its kind has.
AssemblyComponent componentOf(const Json& json, const std::string& where)
{
    if (!json.is_object()) throw Problem{where, "Must be an object."};
    AssemblyComponent c;
    c.name = nameOf(json, "name", where);
    const auto kind = assemblyComponentKindFromName(textOf(json, "kind", where));
    if (!kind) throw Problem{where + "/kind", "Must be mesh, instanced, door, window, light, spline or marker."};
    c.kind = *kind;
    c.tags = textList(json, "tags", where);
    switch (c.kind) {
    case AssemblyComponentKind::Mesh:
        onlyFields(json, {"name", "kind", "mesh", "materials", "transform", "custom_data", "max_distance", "min_distance", "group", "tags"}, where);
        c.group = groupOf(json, where, true);
        c.mesh = nameOf(json, "mesh", where);
        c.materials = textList(json, "materials", where);
        c.transform = transformOf(member(json, "transform", where), where + "/transform");
        if (json.contains("custom_data")) c.customData = numberList(json, "custom_data", where);
        c.maxDistance = distanceOf(json, "max_distance", where);
        c.minDistance = distanceOf(json, "min_distance", where);
        break;
    case AssemblyComponentKind::Instanced: {
        onlyFields(json, {"name", "kind", "mesh", "materials", "instances", "max_distance", "min_distance", "group", "tags"}, where);
        c.group = groupOf(json, where, true);
        c.mesh = nameOf(json, "mesh", where);
        c.materials = textList(json, "materials", where);
        const Json& list = member(json, "instances", where);
        if (!list.is_array()) throw Problem{where + "/instances", "Must be a list."};
        for (std::size_t i = 0; i < list.size(); ++i) c.instances.push_back(instanceOf(list[i], where + "/instances/" + std::to_string(i)));
        c.maxDistance = distanceOf(json, "max_distance", where);
        c.minDistance = distanceOf(json, "min_distance", where);
        break;
    }
    case AssemblyComponentKind::Door:
    case AssemblyComponentKind::Window:
        onlyFields(json, {"name", "kind", "opening", "transform", "leaf_mesh", "hinge", "open_angle", "group", "tags"}, where);
        c.group = groupOf(json, where, true);
        c.opening = nameOf(json, "opening", where);
        c.transform = transformOf(member(json, "transform", where), where + "/transform");
        c.leafMesh = textOrNull(json, "leaf_mesh", where);
        c.hinge = vec3Field(json, "hinge", where);
        c.openAngle = numberOf(json, "open_angle", where);
        break;
    case AssemblyComponentKind::Light: {
        onlyFields(json, {"name", "kind", "light", "transform", "intensity_lm", "color", "radius", "cast_shadows", "rect_size", "cone_angles",
                          "source_radius", "soft_source_radius", "source_length", "fixture", "ies", "ies_brightness", "group", "tags"}, where);
        c.group = groupOf(json, where, true);
        const auto light = assemblyLightKindFromName(textOf(json, "light", where));
        if (!light) throw Problem{where + "/light", "Must be point, spot or rect."};
        c.light = *light;
        c.transform = transformOf(member(json, "transform", where), where + "/transform");
        c.intensityLm = distanceOf(json, "intensity_lm", where);
        const Vec3 color = vec3Field(json, "color", where);
        for (const double channel : {color.x, color.y, color.z}) {
            if (channel < 0.0 || channel > 1.0) throw Problem{where + "/color", "Each value must be from 0 to 1."};
        }
        c.color = {color.x, color.y, color.z};
        c.radius = distanceOf(json, "radius", where);
        c.castShadows = flagOf(json, "cast_shadows", where);
        if (json.contains("rect_size")) {
            const std::vector<double> v = numberList(json, "rect_size", where);
            if (v.size() != 2 || v[0] <= 0.0 || v[1] <= 0.0) throw Problem{where + "/rect_size", "Must be two numbers above zero."};
            c.rectSize = {v[0], v[1]};
        }
        if (json.contains("cone_angles")) {
            const std::vector<double> v = numberList(json, "cone_angles", where);
            if (v.size() != 2 || v[0] < 0.0 || v[1] > 90.0 || v[0] > v[1]) throw Problem{where + "/cone_angles", "Must be inner and outer angles from 0 to 90, inner not above outer."};
            c.coneAngles = {v[0], v[1]};
        }
        if (json.contains("source_radius")) c.sourceRadius = distanceOf(json, "source_radius", where);
        if (json.contains("soft_source_radius")) c.softSourceRadius = distanceOf(json, "soft_source_radius", where);
        if (json.contains("source_length")) c.sourceLength = distanceOf(json, "source_length", where);
        c.fixture = textOrNull(json, "fixture", where);
        if (json.contains("ies")) c.ies = nameOf(json, "ies", where);
        if (json.contains("ies_brightness")) c.iesBrightness = flagOf(json, "ies_brightness", where);
        break;
    }
    case AssemblyComponentKind::Spline: {
        onlyFields(json, {"name", "kind", "points", "closed", "group", "tags"}, where);
        c.group = groupOf(json, where, false);
        const Json& points = member(json, "points", where);
        if (!points.is_array()) throw Problem{where + "/points", "Must be a list of points."};
        for (std::size_t i = 0; i < points.size(); ++i) c.points.push_back(vec3Of(points[i], where + "/points/" + std::to_string(i)));
        c.closed = flagOf(json, "closed", where);
        break;
    }
    case AssemblyComponentKind::Marker:
        onlyFields(json, {"name", "kind", "transform", "group", "tags"}, where);
        c.group = groupOf(json, where, false);
        c.transform = transformOf(member(json, "transform", where), where + "/transform");
        break;
    }
    return c;
}

// One component in its file form.
Json componentToJson(const AssemblyComponent& c)
{
    Json json = Json::object();
    json["name"] = c.name;
    json["kind"] = std::string(assemblyComponentKindName(c.kind));
    switch (c.kind) {
    case AssemblyComponentKind::Mesh:
        json["mesh"] = c.mesh;
        json["materials"] = c.materials;
        json["transform"] = transformToJson(c.transform);
        if (!c.customData.empty()) json["custom_data"] = numbers(c.customData);
        json["max_distance"] = rounded(c.maxDistance);
        json["min_distance"] = rounded(c.minDistance);
        break;
    case AssemblyComponentKind::Instanced: {
        json["mesh"] = c.mesh;
        json["materials"] = c.materials;
        Json list = Json::array();
        for (const AssemblyInstance& i : c.instances) {
            Json entry = Json::object();
            entry["transform"] = transformToJson(i.transform);
            if (!i.customData.empty()) entry["custom_data"] = numbers(i.customData);
            list.push_back(std::move(entry));
        }
        json["instances"] = std::move(list);
        json["max_distance"] = rounded(c.maxDistance);
        json["min_distance"] = rounded(c.minDistance);
        break;
    }
    case AssemblyComponentKind::Door:
    case AssemblyComponentKind::Window:
        json["opening"] = c.opening;
        json["transform"] = transformToJson(c.transform);
        json["leaf_mesh"] = c.leafMesh.empty() ? Json(nullptr) : Json(c.leafMesh);
        json["hinge"] = xyz(c.hinge);
        json["open_angle"] = rounded(c.openAngle);
        break;
    case AssemblyComponentKind::Light:
        json["light"] = std::string(assemblyLightKindName(c.light));
        json["transform"] = transformToJson(c.transform);
        json["intensity_lm"] = rounded(c.intensityLm);
        json["color"] = Json::array({rounded(c.color[0]), rounded(c.color[1]), rounded(c.color[2])});
        json["radius"] = rounded(c.radius);
        json["cast_shadows"] = c.castShadows;
        if (c.light == AssemblyLightKind::Rect) json["rect_size"] = Json::array({rounded(c.rectSize[0]), rounded(c.rectSize[1])});
        if (c.light == AssemblyLightKind::Spot) json["cone_angles"] = Json::array({rounded(c.coneAngles[0]), rounded(c.coneAngles[1])});
        if (c.light != AssemblyLightKind::Rect) {
            if (c.sourceRadius > 0.0) json["source_radius"] = rounded(c.sourceRadius);
            if (c.softSourceRadius > 0.0) json["soft_source_radius"] = rounded(c.softSourceRadius);
            if (c.sourceLength > 0.0) json["source_length"] = rounded(c.sourceLength);
        }
        json["fixture"] = c.fixture.empty() ? Json(nullptr) : Json(c.fixture);
        if (!c.ies.empty()) json["ies"] = c.ies;
        if (c.iesBrightness) json["ies_brightness"] = true;
        break;
    case AssemblyComponentKind::Spline: {
        Json points = Json::array();
        for (const Vec3& p : c.points) points.push_back(xyz(p));
        json["points"] = std::move(points);
        json["closed"] = c.closed;
        break;
    }
    case AssemblyComponentKind::Marker:
        json["transform"] = transformToJson(c.transform);
        break;
    }
    if (!c.group.empty()) json["group"] = c.group;
    json["tags"] = c.tags;
    return json;
}

}

// The name of a mesh role.
std::string_view assemblyMeshRoleName(AssemblyMeshRole role)
{
    switch (role) {
    case AssemblyMeshRole::Shell: return "shell";
    case AssemblyMeshRole::Part: return "part";
    case AssemblyMeshRole::Opening: return "opening";
    case AssemblyMeshRole::Kit: return "kit";
    case AssemblyMeshRole::Library: return "library";
    case AssemblyMeshRole::Far: return "far";
    case AssemblyMeshRole::Exterior: return "exterior";
    }
    return "shell";
}

// The role with a name, if there is one.
std::optional<AssemblyMeshRole> assemblyMeshRoleFromName(std::string_view name)
{
    for (const AssemblyMeshRole role : {AssemblyMeshRole::Shell, AssemblyMeshRole::Part, AssemblyMeshRole::Opening, AssemblyMeshRole::Kit,
                                        AssemblyMeshRole::Library, AssemblyMeshRole::Far, AssemblyMeshRole::Exterior}) {
        if (assemblyMeshRoleName(role) == name) return role;
    }
    return std::nullopt;
}

// The name of a collision kind.
std::string_view assemblyCollisionName(AssemblyCollision collision)
{
    switch (collision) {
    case AssemblyCollision::Ucx: return "ucx";
    case AssemblyCollision::Box: return "box";
    case AssemblyCollision::Convex: return "convex";
    case AssemblyCollision::None: return "none";
    }
    return "none";
}

// The collision kind with a name, if there is one.
std::optional<AssemblyCollision> assemblyCollisionFromName(std::string_view name)
{
    for (const AssemblyCollision c : {AssemblyCollision::Ucx, AssemblyCollision::Box, AssemblyCollision::Convex, AssemblyCollision::None}) {
        if (assemblyCollisionName(c) == name) return c;
    }
    return std::nullopt;
}

// The name of a component kind.
std::string_view assemblyComponentKindName(AssemblyComponentKind kind)
{
    switch (kind) {
    case AssemblyComponentKind::Mesh: return "mesh";
    case AssemblyComponentKind::Instanced: return "instanced";
    case AssemblyComponentKind::Door: return "door";
    case AssemblyComponentKind::Window: return "window";
    case AssemblyComponentKind::Light: return "light";
    case AssemblyComponentKind::Spline: return "spline";
    case AssemblyComponentKind::Marker: return "marker";
    }
    return "mesh";
}

// The component kind with a name, if there is one.
std::optional<AssemblyComponentKind> assemblyComponentKindFromName(std::string_view name)
{
    for (const AssemblyComponentKind kind : {AssemblyComponentKind::Mesh, AssemblyComponentKind::Instanced, AssemblyComponentKind::Door,
                                             AssemblyComponentKind::Window, AssemblyComponentKind::Light, AssemblyComponentKind::Spline,
                                             AssemblyComponentKind::Marker}) {
        if (assemblyComponentKindName(kind) == name) return kind;
    }
    return std::nullopt;
}

// The name of a light kind.
std::string_view assemblyLightKindName(AssemblyLightKind kind)
{
    switch (kind) {
    case AssemblyLightKind::Point: return "point";
    case AssemblyLightKind::Spot: return "spot";
    case AssemblyLightKind::Rect: return "rect";
    }
    return "point";
}

// The light kind with a name, if there is one.
std::optional<AssemblyLightKind> assemblyLightKindFromName(std::string_view name)
{
    for (const AssemblyLightKind kind : {AssemblyLightKind::Point, AssemblyLightKind::Spot, AssemblyLightKind::Rect}) {
        if (assemblyLightKindName(kind) == name) return kind;
    }
    return std::nullopt;
}

// The assembly in its file form.
Json exportAssemblyToJson(const ExportAssembly& assembly)
{
    Json json = Json::object();
    json["format"] = std::string(kExportAssemblyFormat);
    json["version"] = kExportAssemblyVersion;
    json["building"] = assembly.building;

    Json meshes = Json::array();
    for (const AssemblyMesh& m : assembly.meshes) {
        Json entry = Json::object();
        entry["id"] = m.id;
        entry["role"] = std::string(assemblyMeshRoleName(m.role));
        entry["file"] = m.file;
        entry["asset"] = m.asset;
        entry["folder"] = m.folder;
        entry["hash"] = m.hash;
        entry["changed"] = m.changed;
        entry["translucent"] = m.translucent;
        entry["slots"] = m.slotNames;
        entry["collision"] = std::string(assemblyCollisionName(m.collision));
        meshes.push_back(std::move(entry));
    }
    json["meshes"] = std::move(meshes);

    Json materials = Json::array();
    for (const AssemblyMaterial& m : assembly.materials) materials.push_back(Json{{"key", m.key}, {"hash", m.hash}, {"changed", m.changed}});
    json["materials"] = std::move(materials);
    Json textures = Json::array();
    for (const AssemblyTexture& t : assembly.textures) textures.push_back(Json{{"file", t.file}, {"hash", t.hash}, {"changed", t.changed}});
    json["textures"] = std::move(textures);

    Json components = Json::array();
    for (const AssemblyComponent& c : assembly.components) components.push_back(componentToJson(c));
    json["components"] = std::move(components);
    json["tags"] = assembly.tags;
    if (assembly.budgets) {
        json["budgets"] = Json{{"lights", assembly.budgets->lights ? Json(*assembly.budgets->lights) : Json(nullptr)},
                               {"shadowed_lights", assembly.budgets->shadowedLights ? Json(*assembly.budgets->shadowedLights) : Json(nullptr)}};
    } else {
        json["budgets"] = nullptr;
    }
    if (!assembly.glow.empty()) {
        Json glow = Json::array();
        for (const AssemblyGlow& g : assembly.glow) {
            glow.push_back(Json{{"light", g.light}, {"material", g.material.empty() ? Json(nullptr) : Json(g.material)}, {"nits", g.nits}});
        }
        json["glow"] = std::move(glow);
    }
    json["shadow_overlap"] = assembly.shadowOverlap;
    return json;
}

// Reads the file form.
ExportAssemblyRead exportAssemblyFromJson(const Json& json)
{
    ExportAssemblyRead result;
    try {
        onlyFields(json, {"format", "version", "building", "meshes", "materials", "textures", "components", "tags", "budgets", "glow", "shadow_overlap"}, "");
        if (textOf(json, "format", "") != kExportAssemblyFormat) throw Problem{"/format", "This is not an export assembly file."};
        const Json& version = member(json, "version", "");
        if (!version.is_number_integer()) throw Problem{"/version", "Must be a whole number."};
        if (version.get<long long>() > kExportAssemblyVersion) {
            result.status = fail(ErrorCode::UnsupportedVersion, newerFileMessage("the assembly file", version.get<long long>()), "/version");
            return result;
        }
        if (version.get<long long>() != kExportAssemblyVersion) throw Problem{"/version", "This version is not known."};

        ExportAssembly assembly;
        assembly.building = nameOf(json, "building", "");

        std::set<std::string> meshIds;
        const Json& meshes = member(json, "meshes", "");
        if (!meshes.is_array()) throw Problem{"/meshes", "Must be a list."};
        for (std::size_t i = 0; i < meshes.size(); ++i) {
            AssemblyMesh mesh = meshOf(meshes[i], "/meshes/" + std::to_string(i));
            if (!meshIds.insert(mesh.id).second) throw Problem{"/meshes/" + std::to_string(i) + "/id", "This mesh id is used twice."};
            assembly.meshes.push_back(std::move(mesh));
        }

        const Json& materials = member(json, "materials", "");
        if (!materials.is_array()) throw Problem{"/materials", "Must be a list."};
        for (std::size_t i = 0; i < materials.size(); ++i) {
            const std::string where = "/materials/" + std::to_string(i);
            onlyFields(materials[i], {"key", "hash", "changed"}, where);
            assembly.materials.push_back({nameOf(materials[i], "key", where), hashOf(materials[i], where), flagOf(materials[i], "changed", where)});
        }
        const Json& textures = member(json, "textures", "");
        if (!textures.is_array()) throw Problem{"/textures", "Must be a list."};
        for (std::size_t i = 0; i < textures.size(); ++i) {
            const std::string where = "/textures/" + std::to_string(i);
            onlyFields(textures[i], {"file", "hash", "changed"}, where);
            assembly.textures.push_back({nameOf(textures[i], "file", where), hashOf(textures[i], where), flagOf(textures[i], "changed", where)});
        }

        std::set<std::string> names;
        const Json& components = member(json, "components", "");
        if (!components.is_array()) throw Problem{"/components", "Must be a list."};
        for (std::size_t i = 0; i < components.size(); ++i) {
            const std::string where = "/components/" + std::to_string(i);
            AssemblyComponent c = componentOf(components[i], where);
            if (!names.insert(c.name).second) throw Problem{where + "/name", "This component name is used twice."};
            if (!c.mesh.empty() && !meshIds.contains(c.mesh)) throw Problem{where + "/mesh", "This mesh is not in the meshes list."};
            if (!c.leafMesh.empty() && !meshIds.contains(c.leafMesh)) throw Problem{where + "/leaf_mesh", "This mesh is not in the meshes list."};
            assembly.components.push_back(std::move(c));
        }
        assembly.tags = textList(json, "tags", "");

        const Json& budgets = member(json, "budgets", "");
        if (!budgets.is_null()) {
            onlyFields(budgets, {"lights", "shadowed_lights"}, "/budgets");
            AssemblyBudgets b;
            for (const auto& [key, field] : {std::pair<const char*, std::optional<int>*>{"lights", &b.lights},
                                             std::pair<const char*, std::optional<int>*>{"shadowed_lights", &b.shadowedLights}}) {
                const Json& v = member(budgets, key, "/budgets");
                if (v.is_null()) continue;
                if (!v.is_number_integer() || v.get<long long>() < 0) throw Problem{std::string("/budgets/") + key, "Must be a whole number or null."};
                *field = static_cast<int>(v.get<long long>());
            }
            assembly.budgets = b;
        }
        if (const auto glow = json.find("glow"); glow != json.end()) {
            if (!glow->is_array()) throw Problem{"/glow", "Must be a list."};
            for (std::size_t i = 0; i < glow->size(); ++i) {
                const std::string where = "/glow/" + std::to_string(i);
                const Json& entry = (*glow)[i];
                onlyFields(entry, {"light", "material", "nits"}, where);
                AssemblyGlow g;
                g.light = nameOf(entry, "light", where);
                g.material = textOrNull(entry, "material", where);
                const Json& nits = member(entry, "nits", where);
                if (!nits.is_number() || nits.get<double>() < 0.0) throw Problem{where + "/nits", "Must be a number, 0 or more."};
                g.nits = nits.get<double>();
                assembly.glow.push_back(std::move(g));
            }
        }
        if (const auto overlap = json.find("shadow_overlap"); overlap != json.end()) {
            if (!overlap->is_number_integer() || overlap->get<long long>() < 0) throw Problem{"/shadow_overlap", "Must be a whole number, 0 or more."};
            assembly.shadowOverlap = static_cast<int>(overlap->get<long long>());
        }
        result.assembly = std::move(assembly);
    } catch (const Problem& problem) {
        result.status = fail(ErrorCode::BadFile, "The export assembly is not valid: " + problem.message, problem.where);
        result.assembly = {};
    }
    return result;
}

// Writes the assembly to a file.
Status writeExportAssembly(const fs::path& file, const ExportAssembly& assembly)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const std::string text = exportAssemblyToJson(assembly).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    return fileio::writeAtomic(file, text);
}

// Reads an assembly file.
ExportAssemblyRead readExportAssembly(const fs::path& file)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        ExportAssemblyRead out;
        out.status = fail(ErrorCode::NotFound, "There is no assembly file at " + pathToUtf8(file) + ".");
        return out;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        ExportAssemblyRead out;
        out.status = fail(ErrorCode::CannotRead, "The assembly file " + pathToUtf8(file) + " could not be opened.");
        return out;
    }
    const Json json = Json::parse(in, nullptr, false);
    if (json.is_discarded()) {
        ExportAssemblyRead out;
        out.status = fail(ErrorCode::BadFile, "The assembly file " + pathToUtf8(file) + " is not valid JSON.");
        return out;
    }
    return exportAssemblyFromJson(json);
}

}
