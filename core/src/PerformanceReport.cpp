#include "plynth/core/PerformanceReport.h"
#include "plynth/core/ExportBudgetReport.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace plynth {

// The floors of a plan in plan order.
std::vector<PerformanceFloorName> performanceFloorNames(const Plan& plan)
{
    std::vector<PerformanceFloorName> out;
    for (const Floor& floor : plan.floors) out.push_back({floor.id, floor.name.empty() ? floor.id : floor.name});
    return out;
}

// A byte count in plain words.
std::string memoryWords(long long bytes)
{
    constexpr double kKilo = 1024.0;
    const double value = static_cast<double>(bytes);
    char text[48];
    if (value >= kKilo * kKilo * kKilo) {
        std::snprintf(text, sizeof(text), "%.1f GB", value / (kKilo * kKilo * kKilo));
    } else if (value >= kKilo * kKilo) {
        std::snprintf(text, sizeof(text), "%.0f MB", value / (kKilo * kKilo));
    } else {
        std::snprintf(text, sizeof(text), "%.0f KB", value / kKilo);
    }
    return text;
}

// The limits the report is over.
std::vector<PerformanceOver> performanceOver(const PerformanceReport& report, const ExportBudget& budget)
{
    std::vector<PerformanceOver> over;
    if (!report.measured) return over;
    const PerformanceCounts& b = report.building;
    if (budget.drawCalls && b.drawCalls > *budget.drawCalls) {
        over.push_back({"draw_calls", {}, b.drawCalls, *budget.drawCalls,
                        "The building makes " + std::to_string(b.drawCalls) + " draw calls and the budget is " +
                            std::to_string(*budget.drawCalls) + "."});
    }
    if (budget.textureMemory && b.textureMemory > *budget.textureMemory) {
        over.push_back({"texture_memory", {}, b.textureMemory, *budget.textureMemory,
                        "The textures take " + memoryWords(b.textureMemory) + " of memory and the budget is " +
                            memoryWords(*budget.textureMemory) + "."});
    }
    if (budget.lights && b.lights > *budget.lights) {
        over.push_back({"lights", {}, b.lights, *budget.lights,
                        "The building has " + std::to_string(b.lights) + " lights and the budget is " +
                            std::to_string(*budget.lights) + "."});
    }
    if (budget.shadowLights && b.shadowLights > *budget.shadowLights) {
        over.push_back({"shadow_lights", {}, b.shadowLights, *budget.shadowLights,
                        "The building has " + std::to_string(b.shadowLights) + " lights that cast shadows and the budget is " +
                            std::to_string(*budget.shadowLights) + "."});
    }
    return over;
}

namespace {

// One row of counts in the report's form.
Json countsToJson(const PerformanceCounts& c)
{
    Json json{{"meshes", c.meshes},
                {"triangles", c.triangles},
                {"draw_calls", c.drawCalls},
                {"textures", c.textures},
                {"texture_memory", c.textureMemory},
                {"lights", c.lights},
                {"shadow_lights", c.shadowLights}};
    if (c.libraryPlacements > 0) json["library_placements"] = c.libraryPlacements;
    if (c.trianglesPartial) json["triangles_partial"] = true;
    if (c.memoryPartial) json["memory_partial"] = true;
    return json;
}

// Reads a whole number of at least 0, throwing where it is when it is not one.
long long wholeNumber(const Json& object, const char* key, const std::string& where)
{
    if (!object.is_object() || !object.contains(key)) throw std::string(where + "/" + key);
    const Json& v = object[key];
    if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string(where + "/" + key);
    return v.get<long long>();
}

// Reads one row of counts.
PerformanceCounts countsFromJson(const Json& json, const std::string& where)
{
    PerformanceCounts c;
    c.meshes = static_cast<int>(wholeNumber(json, "meshes", where));
    c.triangles = wholeNumber(json, "triangles", where);
    c.drawCalls = wholeNumber(json, "draw_calls", where);
    c.textures = static_cast<int>(wholeNumber(json, "textures", where));
    c.textureMemory = wholeNumber(json, "texture_memory", where);
    c.lights = static_cast<int>(wholeNumber(json, "lights", where));
    c.shadowLights = static_cast<int>(wholeNumber(json, "shadow_lights", where));
    if (json.contains("library_placements")) c.libraryPlacements = static_cast<int>(wholeNumber(json, "library_placements", where));
    if (json.contains("triangles_partial")) {
        if (!json["triangles_partial"].is_boolean()) throw std::string(where + "/triangles_partial");
        c.trianglesPartial = json["triangles_partial"].get<bool>();
    }
    if (json.contains("memory_partial")) {
        if (!json["memory_partial"].is_boolean()) throw std::string(where + "/memory_partial");
        c.memoryPartial = json["memory_partial"].get<bool>();
    }
    return c;
}

}

// The report in its JSON form.
Json performanceToJson(const PerformanceReport& report, const ExportBudget& budget)
{
    Json floors = Json::array();
    for (const PerformanceFloor& f : report.floors) {
        floors.push_back(Json{{"id", f.id}, {"name", f.name}, {"counts", countsToJson(f.counts)}});
    }
    Json json = Json::object();
    json["building"] = countsToJson(report.building);
    json["floors"] = std::move(floors);
    if (report.kit) json["kit"] = countsToJson(*report.kit);
    Json over = Json::array();
    for (const PerformanceOver& o : performanceOver(report, budget)) {
        over.push_back(Json{{"limit", o.limit}, {"value", o.value}, {"budget", o.budget}, {"message", o.message}});
    }
    if (!over.empty()) json["over"] = std::move(over);
    return json;
}

// Reads the report back.
std::optional<PerformanceReport> performanceFromJson(const Json& json, Status& status)
{
    status = {};
    if (json.is_null() || json.is_discarded()) return std::nullopt;
    try {
        if (!json.is_object() || !json.contains("building") || !json.contains("floors") || !json["floors"].is_array()) {
            throw std::string("/performance");
        }
        PerformanceReport report;
        report.measured = true;
        report.building = countsFromJson(json["building"], "/performance/building");
        const Json& floors = json["floors"];
        for (std::size_t i = 0; i < floors.size(); ++i) {
            const std::string where = "/performance/floors/" + std::to_string(i);
            if (!floors[i].is_object() || !floors[i].contains("id") || !floors[i]["id"].is_string() ||
                !floors[i].contains("name") || !floors[i]["name"].is_string() || !floors[i].contains("counts")) {
                throw where;
            }
            report.floors.push_back({floors[i]["id"].get<std::string>(), floors[i]["name"].get<std::string>(),
                                     countsFromJson(floors[i]["counts"], where + "/counts")});
        }
        if (json.contains("kit")) report.kit = countsFromJson(json["kit"], "/performance/kit");
        return report;
    } catch (const std::string& where) {
        status = fail(ErrorCode::BadFile, "The performance report is not valid: the field " + where + " is missing or has the wrong type.", where);
        return std::nullopt;
    }
}

}
