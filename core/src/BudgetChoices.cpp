#include "plynth/core/BudgetChoices.h"

#include "plynth/core/ExportBudget.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

// The size classes in order with their upper size and default distance.
struct ClassDefault {
    const char* name;
    double maxSide;
    double distance;
};
constexpr ClassDefault kCullDefaults[] = {{"tiny", 0.15, 10.0}, {"small", 0.5, 25.0}, {"medium", 1.5, 60.0}};

// True for a whole number that is a power of two.
bool powerOfTwo(int value)
{
    return value > 0 && (value & (value - 1)) == 0;
}

// Makes a refusal with a path to the bad value.
Status bad(std::string message, const std::string& where)
{
    return fail(ErrorCode::InvalidValue, std::move(message), where);
}

// Reads a boolean field, missing keeping the value.
Status readFlag(const Json& json, const char* key, bool& out, const std::string& where)
{
    auto it = json.find(key);
    if (it == json.end()) return {};
    if (!it->is_boolean()) return bad(std::string("The field \"") + key + "\" must be true or false.", where + "/" + key);
    out = it->get<bool>();
    return {};
}

// Reads a number field, missing keeping the value.
Status readNumber(const Json& json, const char* key, double& out, const std::string& where)
{
    auto it = json.find(key);
    if (it == json.end()) return {};
    if (!it->is_number()) return bad(std::string("The field \"") + key + "\" must be a number.", where + "/" + key);
    out = it->get<double>();
    return {};
}

// Reads a whole number field, missing keeping the value.
Status readWhole(const Json& json, const char* key, int& out, const std::string& where)
{
    auto it = json.find(key);
    if (it == json.end()) return {};
    if (!it->is_number_integer()) return bad(std::string("The field \"") + key + "\" must be a whole number.", where + "/" + key);
    const long long value = it->get<long long>();
    out = static_cast<int>(std::clamp(value, -2000000000LL, 2000000000LL));
    return {};
}

// Refuses a field that is not an object.
Status expectObject(const Json& json, const std::string& where)
{
    if (!json.is_object()) return bad("This setting must be an object.", where);
    return {};
}

}

std::string_view lightRoleName(LightRole role)
{
    switch (role) {
    case LightRole::Main: return "main";
    case LightRole::Task: return "task";
    case LightRole::Accent: return "accent";
    }
    return "main";
}

std::optional<LightRole> lightRoleFromName(std::string_view name)
{
    if (name == "main") return LightRole::Main;
    if (name == "task") return LightRole::Task;
    if (name == "accent") return LightRole::Accent;
    return std::nullopt;
}

bool isPartTextureKind(std::string_view kind)
{
    return std::find(std::begin(kPartTextureKinds), std::end(kPartTextureKinds), kind) != std::end(kPartTextureKinds);
}

bool isCullClassName(std::string_view name)
{
    return std::any_of(std::begin(kCullDefaults), std::end(kCullDefaults),
                       [&](const ClassDefault& c) { return name == c.name; });
}

std::vector<CullClass> cullClasses(const CullBudget& budget)
{
    std::vector<CullClass> out;
    if (!budget.enabled) return out;
    for (const ClassDefault& c : kCullDefaults) {
        const auto found = budget.distances.find(c.name);
        out.push_back({c.name, c.maxSide, found == budget.distances.end() ? c.distance : found->second});
    }
    return out;
}

std::optional<double> cullDistanceFor(const CullBudget& budget, double largestSide)
{
    for (const CullClass& c : cullClasses(budget)) {
        if (largestSide <= c.maxSide) {
            if (c.distance <= 0.0) return std::nullopt;
            return c.distance;
        }
    }
    return std::nullopt;
}

Status checkPartTextureBudget(const PartTextureBudget& budget)
{
    for (const auto& [kind, size] : budget.sizes) {
        if (!isPartTextureKind(kind)) {
            return fail(ErrorCode::InvalidValue,
                        "\"" + kind + "\" is not a kind of part. Use item, door, window, railing, stair or part.");
        }
        if (!powerOfTwo(size) || size < kMinBudgetTextureSize || size > kMaxBudgetTextureSize) {
            return fail(ErrorCode::InvalidValue, "The texture size for " + kind + " must be a power of two from " +
                                                     std::to_string(kMinBudgetTextureSize) + " to " +
                                                     std::to_string(kMaxBudgetTextureSize) + ".");
        }
    }
    for (const std::string& material : budget.heroMaterials) {
        if (material.empty()) return fail(ErrorCode::InvalidValue, "A hero material id must not be empty.");
    }
    return {};
}

Status checkLightBudget(const LightBudget& budget)
{
    if (budget.shadowLightsPerRoom && (*budget.shadowLightsPerRoom < 0 || *budget.shadowLightsPerRoom > 1000)) {
        return fail(ErrorCode::InvalidValue, "The shadow lights allowed in a room must be a whole number from 0 to 1000.");
    }
    for (const auto& [id, choice] : budget.perLight) {
        if (id.empty()) return fail(ErrorCode::InvalidValue, "A light choice needs the light's id.");
        if (choice.range && (!(*choice.range >= kMinLightRange) || *choice.range > kMaxLightRange)) {
            return fail(ErrorCode::InvalidValue, "The range of a light must be from 0.5 to 500 metres.");
        }
    }
    return {};
}

Status checkCullBudget(const CullBudget& budget)
{
    for (const auto& [name, distance] : budget.distances) {
        if (!isCullClassName(name)) {
            return fail(ErrorCode::InvalidValue, "\"" + name + "\" is not a size class. Use tiny, small or medium.");
        }
        if (distance != 0.0 && !(distance >= kMinCullDistance && distance <= kMaxCullDistance)) {
            return fail(ErrorCode::InvalidValue, "A cull distance must be from 1 to 10000 metres, or 0 for never.");
        }
    }
    return {};
}

Status checkFarProxyBudget(const FarProxyBudget& budget)
{
    if (!powerOfTwo(budget.textureSize) || budget.textureSize < kMinFarTextureSize || budget.textureSize > kMaxFarTextureSize) {
        return fail(ErrorCode::InvalidValue, "The far proxy texture size must be a power of two from " +
                                                 std::to_string(kMinFarTextureSize) + " to " +
                                                 std::to_string(kMaxFarTextureSize) + ".");
    }
    if (budget.triangles < kMinFarTriangles || budget.triangles > kMaxFarTriangles) {
        return fail(ErrorCode::InvalidValue, "The far proxy triangle count must be a whole number from " +
                                                 std::to_string(kMinFarTriangles) + " to " + std::to_string(kMaxFarTriangles) + ".");
    }
    if (!(budget.distance >= kMinFarDistance && budget.distance <= kMaxFarDistance)) {
        return fail(ErrorCode::InvalidValue, "The far proxy distance must be from 10 to 100000 metres.");
    }
    return {};
}

Json partTextureBudgetToJson(const PartTextureBudget& budget)
{
    if (budget.isDefault()) return nullptr;
    Json out = Json::object();
    if (!budget.sizes.empty()) {
        Json sizes = Json::object();
        for (const auto& [kind, size] : budget.sizes) sizes[kind] = size;
        out["sizes"] = std::move(sizes);
    }
    if (!budget.heroMaterials.empty()) out["hero_materials"] = budget.heroMaterials;
    if (budget.streaming) out["streaming"] = true;
    return out;
}

Json lightBudgetToJson(const LightBudget& budget)
{
    if (budget.isDefault()) return nullptr;
    Json out = Json::object();
    out["enabled"] = budget.enabled;
    out["shadows"] = budget.shadows;
    out["fit_range"] = budget.fitRange;
    if (budget.shadowLightsPerRoom) out["shadow_lights_per_room"] = *budget.shadowLightsPerRoom;
    if (!budget.perLight.empty()) {
        Json lights = Json::object();
        for (const auto& [id, choice] : budget.perLight) {
            if (choice.isDefault()) continue;
            Json entry = Json::object();
            if (choice.shadow) entry["shadow"] = *choice.shadow;
            if (choice.range) entry["range"] = *choice.range;
            if (choice.role) entry["role"] = std::string(lightRoleName(*choice.role));
            if (choice.realLight) entry["real_light"] = *choice.realLight;
            lights[id] = std::move(entry);
        }
        if (!lights.empty()) out["lights"] = std::move(lights);
    }
    return out;
}

Json cullBudgetToJson(const CullBudget& budget)
{
    if (budget.isDefault()) return nullptr;
    Json out = Json::object();
    out["enabled"] = budget.enabled;
    if (!budget.distances.empty()) {
        Json distances = Json::object();
        for (const auto& [name, distance] : budget.distances) distances[name] = distance;
        out["distances"] = std::move(distances);
    }
    return out;
}

Json farProxyBudgetToJson(const FarProxyBudget& budget)
{
    if (budget.isDefault()) return nullptr;
    Json out = Json::object();
    if (budget.chosen) out["enabled"] = budget.enabled;
    out["texture_size"] = budget.textureSize;
    out["triangles"] = budget.triangles;
    out["distance"] = budget.distance;
    return out;
}

Status partTextureBudgetFromJson(const Json& json, PartTextureBudget& out)
{
    out = {};
    if (json.is_null()) return {};
    const std::string where = "/part_textures";
    if (Status s = expectObject(json, where); !s.ok()) return s;
    if (auto it = json.find("sizes"); it != json.end()) {
        if (!it->is_object()) return bad("The part texture sizes must be an object of kind to size.", where + "/sizes");
        for (const auto& [kind, size] : it->items()) {
            // Set dressing was removed in 0.6.0; an older project's size for it is dropped.
            if (kind == kRemovedDressingKind) continue;
            if (!size.is_number_integer()) return bad("The texture size for " + kind + " must be a whole number.", where + "/sizes/" + kind);
            out.sizes[kind] = static_cast<int>(std::clamp(size.get<long long>(), 0LL, 1000000LL));
        }
    }
    if (auto it = json.find("hero_materials"); it != json.end()) {
        if (!it->is_array()) return bad("The hero materials must be a list of material ids.", where + "/hero_materials");
        for (const Json& id : *it) {
            if (!id.is_string()) return bad("A hero material must be a material id.", where + "/hero_materials");
            out.heroMaterials.push_back(id.get<std::string>());
        }
    }
    if (Status s = readFlag(json, "streaming", out.streaming, where); !s.ok()) return s;
    return checkPartTextureBudget(out);
}

Status lightBudgetFromJson(const Json& json, LightBudget& out)
{
    out = {};
    if (json.is_null()) return {};
    const std::string where = "/light_budget";
    if (Status s = expectObject(json, where); !s.ok()) return s;
    if (Status s = readFlag(json, "enabled", out.enabled, where); !s.ok()) return s;
    if (Status s = readFlag(json, "shadows", out.shadows, where); !s.ok()) return s;
    if (Status s = readFlag(json, "fit_range", out.fitRange, where); !s.ok()) return s;
    if (auto it = json.find("shadow_lights_per_room"); it != json.end() && !it->is_null()) {
        int value = 0;
        if (Status s = readWhole(json, "shadow_lights_per_room", value, where); !s.ok()) return s;
        out.shadowLightsPerRoom = value;
    }
    if (auto it = json.find("lights"); it != json.end()) {
        if (!it->is_object()) return bad("The light choices must be an object of light id to choice.", where + "/lights");
        for (const auto& [id, entry] : it->items()) {
            const std::string at = where + "/lights/" + id;
            if (Status s = expectObject(entry, at); !s.ok()) return s;
            LightChoice choice;
            bool shadow = false;
            if (entry.contains("shadow")) {
                if (Status s = readFlag(entry, "shadow", shadow, at); !s.ok()) return s;
                choice.shadow = shadow;
            }
            if (entry.contains("range")) {
                double range = 0.0;
                if (Status s = readNumber(entry, "range", range, at); !s.ok()) return s;
                choice.range = range;
            }
            if (auto role = entry.find("role"); role != entry.end()) {
                const std::optional<LightRole> found = role->is_string() ? lightRoleFromName(role->get<std::string>()) : std::nullopt;
                if (!found) return bad("The role of a light must be main, task or accent.", at + "/role");
                choice.role = found;
            }
            if (entry.contains("real_light")) {
                bool real = false;
                if (Status s = readFlag(entry, "real_light", real, at); !s.ok()) return s;
                choice.realLight = real;
            }
            out.perLight[id] = choice;
        }
    }
    return checkLightBudget(out);
}

Status cullBudgetFromJson(const Json& json, CullBudget& out)
{
    out = {};
    if (json.is_null()) return {};
    const std::string where = "/cull";
    if (Status s = expectObject(json, where); !s.ok()) return s;
    if (Status s = readFlag(json, "enabled", out.enabled, where); !s.ok()) return s;
    if (auto it = json.find("distances"); it != json.end()) {
        if (!it->is_object()) return bad("The cull distances must be an object of size class to metres.", where + "/distances");
        for (const auto& [name, distance] : it->items()) {
            if (!distance.is_number()) return bad("The cull distance of " + name + " must be a number.", where + "/distances/" + name);
            out.distances[name] = distance.get<double>();
        }
    }
    return checkCullBudget(out);
}

Status farProxyBudgetFromJson(const Json& json, FarProxyBudget& out)
{
    out = {};
    if (json.is_null()) return {};
    const std::string where = "/far_proxy";
    if (Status s = expectObject(json, where); !s.ok()) return s;
    if (Status s = readFlag(json, "enabled", out.enabled, where); !s.ok()) return s;
    out.chosen = json.contains("enabled");
    if (Status s = readWhole(json, "texture_size", out.textureSize, where); !s.ok()) return s;
    if (Status s = readWhole(json, "triangles", out.triangles, where); !s.ok()) return s;
    if (Status s = readNumber(json, "distance", out.distance, where); !s.ok()) return s;
    return checkFarProxyBudget(out);
}

}
