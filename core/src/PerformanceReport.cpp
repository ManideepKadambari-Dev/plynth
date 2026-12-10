#include "plynth/core/PerformanceReport.h"
#include "plynth/core/ExportBudgetReport.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace plynth {

namespace {

constexpr const char* kNotOnOneFloor = "Not on one floor";

// What one row collects before it is turned into counts: the pictures are kept by name so a picture two meshes show
// counts once.
struct Row {
    PerformanceCounts counts;
    std::set<std::string> textures;
    std::map<std::string, long long> assetTextures; // pictures of library assets: image name to memory
};

// The file name of a picture inside Textures/, from the path the materials file gives.
std::string baseName(const std::string& path)
{
    const std::size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

// The pictures each slot of the export shows, by slot name.
std::map<std::string, std::set<std::string>> texturesBySlot(const ExportMaterialSet* materials)
{
    std::map<std::string, std::set<std::string>> found;
    if (!materials) return found;
    std::map<std::string, const ExportMaterial*> byKey;
    for (const ExportMaterial& m : materials->materials) byKey[m.key] = &m;
    for (const ExportSlot& slot : materials->slotList) {
        const auto it = byKey.find(slot.material);
        if (it == byKey.end()) continue;
        const ExportMaterial& m = *it->second;
        std::set<std::string>& files = found[slot.slot];
        for (const std::string& path : m.textures) {
            if (!path.empty()) files.insert(baseName(path));
        }
        if (!m.ormTexture.empty()) files.insert(baseName(m.ormTexture));
        for (const auto& [channel, path] : m.extraTextures) {
            if (!path.empty()) files.insert(baseName(path));
        }
    }
    return found;
}

// What one picture takes in an engine: the worker's own number, else 4 bytes a pixel with the smaller copies.
long long pictureMemory(const ExportTextureOutput& t)
{
    if (t.memory > 0) return t.memory;
    return textureMemoryBytes(static_cast<long long>(t.width) * t.height);
}

// The rows of one measure, found by floor id. A floor the plan does not list is the row with the empty id.
class Rows {
public:
    explicit Rows(const std::vector<PerformanceFloorName>& floors)
    {
        for (const PerformanceFloorName& f : floors) known_.insert(f.id);
    }

    // The row of a floor id; the shared row for an empty or unknown one.
    Row& of(const std::string& floor) { return rows_[known_.count(floor) != 0 ? floor : std::string()]; }

    const std::map<std::string, Row>& all() const { return rows_; }

private:
    std::set<std::string> known_;
    std::map<std::string, Row> rows_;
};

// Adds one mesh, drawn once for each of placements, to the rows.
void addMesh(Rows& rows, const ExportMeshOutput& mesh, const std::string& floor, long long placements,
             const std::map<std::string, std::set<std::string>>& slotTextures)
{
    if (placements <= 0) return;
    const long long slots = std::max(1, mesh.slotCount);
    const bool spread = !mesh.floorTriangles.empty();
    Row& home = rows.of(spread ? std::string() : floor);
    home.counts.meshes += static_cast<int>(placements);
    home.counts.drawCalls += slots * placements;
    if (spread) {
        for (const auto& [id, triangles] : mesh.floorTriangles) rows.of(id).counts.triangles += triangles * placements;
    } else {
        home.counts.triangles += mesh.triangles * placements;
    }
    for (const std::string& name : mesh.materials) {
        const auto it = slotTextures.find(name);
        if (it != slotTextures.end()) home.textures.insert(it->second.begin(), it->second.end());
    }
}

// Adds one placement of a library asset mesh to its floor's row.
void addLibraryPlacement(Rows& rows, const ExportPartsMesh& mesh, const std::string& floor)
{
    Row& row = rows.of(floor);
    ++row.counts.meshes;
    ++row.counts.libraryPlacements;
    row.counts.drawCalls += std::max(1, mesh.slotCount);
    if (mesh.triangles >= 0) {
        row.counts.triangles += mesh.triangles;
    } else {
        row.counts.trianglesPartial = true;
    }
    for (const ExportAssetTexture& t : mesh.textures) row.assetTextures[t.key] = t.memory;
    if (mesh.texturesUnknown) row.counts.memoryPartial = true;
}

// Adds a count row into a total: sums, and a partial flag is kept.
void addCounts(PerformanceCounts& total, const PerformanceCounts& c)
{
    total.meshes += c.meshes;
    total.triangles += c.triangles;
    total.drawCalls += c.drawCalls;
    total.lights += c.lights;
    total.shadowLights += c.shadowLights;
    total.libraryPlacements += c.libraryPlacements;
    total.trianglesPartial = total.trianglesPartial || c.trianglesPartial;
    total.memoryPartial = total.memoryPartial || c.memoryPartial;
}

}

// The floors of a plan in plan order.
std::vector<PerformanceFloorName> performanceFloorNames(const Plan& plan)
{
    std::vector<PerformanceFloorName> out;
    for (const Floor& floor : plan.floors) out.push_back({floor.id, floor.name.empty() ? floor.id : floor.name});
    return out;
}

// Measures one export.
PerformanceReport measurePerformance(const ExportWorkerOutput& output, const ExportMaterialSet* materials,
                                     const std::vector<PerformanceFloorName>& floors,
                                     const std::vector<PerformanceKitPlacement>& kitPlacements)
{
    PerformanceReport report;
    report.measured = true;
    Rows rows(floors);
    const std::map<std::string, std::set<std::string>> slotTextures = texturesBySlot(materials);

    for (const ExportFileOutput& file : output.files) {
        if (file.meshes.empty()) {
            // A result from before the report: only the file's totals are known, so they sit in the shared row.
            Row& shared = rows.of({});
            shared.counts.triangles += file.triangles;
            shared.counts.drawCalls += file.slotCount > 0 ? file.slotCount : file.objects;
            shared.counts.meshes += static_cast<int>(file.objects);
            continue;
        }
        for (const ExportMeshOutput& mesh : file.meshes) addMesh(rows, mesh, mesh.floor, 1, slotTextures);
    }
    if (output.instances) {
        for (const ExportInstanceMesh& instance : output.instances->meshes) {
            std::map<std::string, long long> placed;
            for (const ExportPlacement& p : instance.placements) ++placed[p.floor];
            for (const auto& [floor, count] : placed) addMesh(rows, instance.mesh, floor, count, slotTextures);
        }
    }
    if (output.parts) {
        if (output.parts->meshes.empty() && output.parts->placements > 0) {
            // A result from before the report: only the number of placements is known, one draw call each at least.
            Row& shared = rows.of({});
            shared.counts.meshes += static_cast<int>(output.parts->placements);
            shared.counts.libraryPlacements += static_cast<int>(output.parts->placements);
            shared.counts.drawCalls += output.parts->placements;
            shared.counts.trianglesPartial = true;
            shared.counts.memoryPartial = true;
        }
        for (const ExportPartsMesh& mesh : output.parts->meshes) {
            for (const std::string& floor : mesh.floors) addLibraryPlacement(rows, mesh, floor);
        }
    }
    Rows kitRows(floors);
    if (output.kit) {
        std::map<std::string, const ExportMeshOutput*> pieces;
        for (const ExportMeshOutput& m : output.kit->meshes) pieces[m.name] = &m;
        for (const PerformanceKitPlacement& placement : kitPlacements) {
            const auto it = pieces.find(placement.mesh);
            if (it == pieces.end()) continue;
            addMesh(rows, *it->second, placement.floor, 1, slotTextures);
            addMesh(kitRows, *it->second, placement.floor, 1, slotTextures);
        }
    }
    for (const ExportLightOutput& light : output.lights) {
        Row& row = rows.of(light.floor);
        ++row.counts.lights;
        if (light.shadow) ++row.counts.shadowLights;
    }

    std::map<std::string, const ExportTextureOutput*> pictures;
    for (const ExportTextureOutput& t : output.textureFiles) {
        if (!t.value) pictures[t.file] = &t;
    }
    const auto finish = [&](Row& row) {
        for (const std::string& file : row.textures) {
            const auto it = pictures.find(file);
            if (it == pictures.end()) continue;
            ++row.counts.textures;
            row.counts.textureMemory += pictureMemory(*it->second);
        }
        for (const auto& [key, memory] : row.assetTextures) {
            ++row.counts.textures;
            row.counts.textureMemory += memory;
        }
    };

    for (const PerformanceFloorName& f : floors) {
        const auto it = rows.all().find(f.id);
        PerformanceFloor entry{f.id, f.name, {}};
        if (it != rows.all().end()) {
            Row row = it->second;
            finish(row);
            entry.counts = row.counts;
        }
        report.floors.push_back(std::move(entry));
    }
    const auto shared = rows.all().find(std::string());
    if (shared != rows.all().end()) {
        Row row = shared->second;
        finish(row);
        if (!(row.counts == PerformanceCounts{})) report.floors.push_back({std::string(), kNotOnOneFloor, row.counts});
    }

    PerformanceCounts& total = report.building;
    for (const PerformanceFloor& f : report.floors) addCounts(total, f.counts);
    for (const auto& [file, picture] : pictures) {
        ++total.textures;
        total.textureMemory += pictureMemory(*picture);
    }
    std::map<std::string, long long> assetPictures;
    for (const auto& [id, row] : rows.all()) assetPictures.insert(row.assetTextures.begin(), row.assetTextures.end());
    for (const auto& [key, memory] : assetPictures) {
        ++total.textures;
        total.textureMemory += memory;
    }

    if (output.kit && !kitPlacements.empty()) {
        PerformanceCounts kit;
        std::set<std::string> kitFiles;
        for (const auto& [id, row] : kitRows.all()) {
            addCounts(kit, row.counts);
            kitFiles.insert(row.textures.begin(), row.textures.end());
        }
        for (const std::string& file : kitFiles) {
            const auto it = pictures.find(file);
            if (it == pictures.end()) continue;
            ++kit.textures;
            kit.textureMemory += pictureMemory(*it->second);
        }
        report.kit = kit;
    }
    return report;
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
