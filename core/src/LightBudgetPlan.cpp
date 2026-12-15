#include "plynth/core/LightBudgetPlan.h"

#include "plynth/core/LightOutput.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace plynth {

namespace {

// What the plan keeps while it gathers the pieces of one light.
struct Gathered {
    Id id;
    std::optional<Id> room;
    bool marker = false;
    LightRole role = LightRole::Main;
    double power = 0.0;
    double lumens = 0.0;
    double range = 0.0;
};

// The distance from a point to the far corner of a room's box, floor to ceiling.
double farCorner(const GameplayRoom& room, const Vec3& at)
{
    const double dx = std::max(std::abs(at.x - room.boundsMin.x), std::abs(at.x - room.boundsMax.x));
    const double dy = std::max(std::abs(at.y - room.boundsMin.y), std::abs(at.y - room.boundsMax.y));
    const double dz = std::max(std::abs(at.z - room.floorZ), std::abs(at.z - room.ceilingZ));
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The watts of one piece, 0 for a marker.
double pieceWatts(const GameplayLight& light)
{
    if (light.strip) return light.strip->power;
    if (light.spot) return light.spot->power;
    return 0.0;
}

}

LightRole defaultLightRole(const GameplayLight& light)
{
    if (light.role) return *light.role;
    if (light.strip) return LightRole::Accent;
    if (light.id.rfind(kFixtureSetIdPrefix, 0) == 0) return LightRole::Main;
    if (light.spot) return LightRole::Task;
    return light.kind == LightKind::Ceiling ? LightRole::Main : LightRole::Task;
}

const PlannedLight* LightBudgetPlan::find(const Id& id) const
{
    const auto it = std::lower_bound(lights.begin(), lights.end(), id, [](const PlannedLight& l, const Id& v) { return l.id < v; });
    return it != lights.end() && it->id == id ? &*it : nullptr;
}

int LightBudgetPlan::shadowLights() const
{
    return static_cast<int>(std::count_if(lights.begin(), lights.end(), [](const PlannedLight& l) { return l.shadow; }));
}

int LightBudgetPlan::lostShadows() const
{
    return static_cast<int>(std::count_if(lights.begin(), lights.end(), [](const PlannedLight& l) { return l.lostShadow; }));
}

int LightBudgetPlan::fittedRanges() const
{
    return static_cast<int>(std::count_if(lights.begin(), lights.end(), [](const PlannedLight& l) { return l.fitted; }));
}

LightBudgetPlan planLightBudget(const GameplayData& data, const LightBudget& budget, const LightRules& rules)
{
    LightBudgetPlan plan;
    if (!budget.enabled && !rules.unreal) return plan;
    plan.enabled = true;
    // Without the project budget an Unreal Engine send follows the link's rules.
    const bool linkRules = rules.unreal && !budget.enabled;
    std::map<Id, const GameplayRoom*> rooms;
    for (const GameplayRoom& room : data.rooms) rooms[room.id] = &room;

    std::map<Id, Gathered> gathered;
    for (const GameplayLight& light : data.lights) {
        Gathered& g = gathered[light.id];
        if (g.id.empty()) {
            g.id = light.id;
            g.room = light.room;
            g.marker = !light.strip && !light.spot;
            g.role = defaultLightRole(light);
        }
        g.power += pieceWatts(light);
        const auto room = light.room ? rooms.find(*light.room) : rooms.end();
        if (g.marker) {
            g.lumens += markerLumens(light.kind, room != rooms.end() ? room->second->area : 0.0);
        } else {
            g.lumens += lumensOfBlenderWatts(pieceWatts(light));
        }
        if (room != rooms.end()) g.range = std::max(g.range, farCorner(*room->second, light.position));
    }

    std::map<Id, std::vector<std::size_t>> byRoom;
    for (const auto& [id, g] : gathered) {
        PlannedLight planned;
        planned.id = id;
        planned.room = g.room;
        const auto choice = budget.perLight.find(id);
        const LightChoice own = choice == budget.perLight.end() ? LightChoice{} : choice->second;
        planned.role = own.role.value_or(g.role);
        planned.real = !rules.unreal || own.realLight.value_or(planned.role != LightRole::Accent);
        if (!planned.real) {
            plan.lights.push_back(std::move(planned));
            continue;
        }
        if (own.shadow) {
            planned.shadow = *own.shadow;
        } else if (!linkRules) {
            planned.shadow = budget.shadows;
        } else if (rules.allShadows) {
            planned.shadow = true;
        } else {
            planned.shadow = planned.role != LightRole::Accent && g.lumens >= kMinShadowLumens &&
                             (g.room || planned.role == LightRole::Main);
        }
        if (own.range) {
            planned.range = *own.range;
        } else if (budget.enabled && budget.fitRange && g.room && g.range > 0.0) {
            planned.range = std::clamp(g.range, kMinFittedRange, kMaxLightRange);
            planned.fitted = true;
        }
        plan.lights.push_back(std::move(planned));
    }
    // The ids came out of an ordered map, so the plan is sorted by id.
    std::optional<int> limit = budget.shadowLightsPerRoom;
    if (linkRules) limit = rules.allShadows ? std::nullopt : std::optional<int>(std::max(rules.shadowsPerRoom, 0));
    if (limit) {
        for (std::size_t i = 0; i < plan.lights.size(); ++i) {
            if (plan.lights[i].shadow && plan.lights[i].room) byRoom[*plan.lights[i].room].push_back(i);
        }
        for (auto& [room, indexes] : byRoom) {
            std::stable_sort(indexes.begin(), indexes.end(), [&](std::size_t a, std::size_t b) {
                const Gathered& ga = gathered[plan.lights[a].id];
                const Gathered& gb = gathered[plan.lights[b].id];
                if (rules.unreal) {
                    const bool mainA = plan.lights[a].role == LightRole::Main;
                    const bool mainB = plan.lights[b].role == LightRole::Main;
                    if (mainA != mainB) return mainA;
                }
                if (ga.marker != gb.marker) return ga.marker;
                if (rules.unreal) return ga.lumens > gb.lumens;
                return ga.power > gb.power;
            });
            for (std::size_t n = static_cast<std::size_t>(*limit); n < indexes.size(); ++n) {
                plan.lights[indexes[n]].shadow = false;
                plan.lights[indexes[n]].lostShadow = true;
            }
        }
    }
    return plan;
}

Json lightBudgetPlanToJob(const LightBudgetPlan& plan)
{
    if (!plan.enabled) return nullptr;
    Json lights = Json::object();
    for (const PlannedLight& light : plan.lights) {
        Json entry = Json::object();
        entry["shadow"] = light.shadow;
        if (light.range) entry["range"] = *light.range;
        lights[light.id] = std::move(entry);
    }
    return Json{{"lights", std::move(lights)}};
}

LightBudgetOutcome lightBudgetOutcome(const LightBudgetPlan& plan)
{
    LightBudgetOutcome out;
    if (!plan.enabled) return out;
    out.enabled = true;
    out.lights = static_cast<int>(plan.lights.size());
    out.shadowLights = plan.shadowLights();
    out.fittedRanges = plan.fittedRanges();
    for (const PlannedLight& light : plan.lights) {
        if (light.lostShadow) out.lost.push_back({light.id, light.room});
    }
    return out;
}

Json lightBudgetOutcomeToJson(const LightBudgetOutcome& outcome)
{
    if (!outcome.enabled) return nullptr;
    Json lost = Json::array();
    for (const LostShadow& l : outcome.lost) {
        lost.push_back(Json{{"light", l.light}, {"room", l.room ? Json(*l.room) : Json(nullptr)}});
    }
    return Json{{"lights", outcome.lights},
                {"shadow_lights", outcome.shadowLights},
                {"fitted_ranges", outcome.fittedRanges},
                {"lost_shadows", std::move(lost)}};
}

LightBudgetOutcome lightBudgetOutcomeFromJson(const Json& json, Status& status)
{
    status = {};
    if (json.is_null()) return {};
    const auto bad = [&](const std::string& where) {
        status = fail(ErrorCode::BadFile, "The light budget in the export report is not valid: the field " + where +
                                              " is missing or has the wrong type.", where);
        return LightBudgetOutcome{};
    };
    if (!json.is_object()) return bad("/budget/light_budget");
    LightBudgetOutcome out;
    out.enabled = true;
    const auto whole = [&](const char* key, int& into) {
        const auto it = json.find(key);
        if (it == json.end() || !it->is_number_integer() || it->get<long long>() < 0) return false;
        into = static_cast<int>(it->get<long long>());
        return true;
    };
    if (!whole("lights", out.lights)) return bad("/budget/light_budget/lights");
    if (!whole("shadow_lights", out.shadowLights)) return bad("/budget/light_budget/shadow_lights");
    if (!whole("fitted_ranges", out.fittedRanges)) return bad("/budget/light_budget/fitted_ranges");
    const auto lost = json.find("lost_shadows");
    if (lost == json.end() || !lost->is_array()) return bad("/budget/light_budget/lost_shadows");
    for (const Json& entry : *lost) {
        if (!entry.is_object() || !entry.contains("light") || !entry["light"].is_string()) return bad("/budget/light_budget/lost_shadows");
        LostShadow l;
        l.light = entry["light"].get<std::string>();
        if (entry.contains("room") && entry["room"].is_string()) l.room = entry["room"].get<std::string>();
        out.lost.push_back(std::move(l));
    }
    return out;
}

}
