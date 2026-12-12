#include "plynth/core/ExportBudgetReport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

// Matrix numbers are written with this many decimals, so the file holds no noise.
constexpr double kMatrixScale = 1e9;

// A number rounded to 9 decimals, without a negative zero.
double rounded(double value)
{
    const double r = std::round(value * kMatrixScale) / kMatrixScale;
    return r == 0.0 ? 0.0 : r;
}

// A triangle count in plain words: millions with one decimal, thousands, or the number itself below 1000.
std::string triangleWords(long long count)
{
    if (count >= 1000000) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f", static_cast<double>(count) / 1000000.0);
        std::string number = text;
        if (number.size() > 2 && number.compare(number.size() - 2, 2, ".0") == 0) number.resize(number.size() - 2);
        return number + " million";
    }
    if (count >= 1000) return std::to_string((count + 500) / 1000) + " thousand";
    return std::to_string(count);
}

// A list of names as one phrase.
std::string joined(const std::vector<std::string>& names)
{
    std::string out;
    for (const std::string& name : names) {
        if (!out.empty()) out += ", ";
        out += name;
    }
    return out;
}

// Adds one mesh to the slot totals.
void countMesh(ExportBudgetReport& report, const ExportMeshOutput& mesh)
{
    report.slotCount += mesh.slotCount;
    if (mesh.slotCount > report.maxMeshSlots) {
        report.maxMeshSlots = mesh.slotCount;
        report.maxSlotsMesh = mesh.name;
    }
}

}

// Engine memory of a texture before compression: 4 bytes a pixel plus a third for the smaller copies.
long long textureMemoryBytes(long long pixels)
{
    if (pixels <= 0) return 0;
    return pixels * 4 + (pixels * 4) / 3;
}

// The textures a cap wrote smaller than their source. A one colour picture written as 4 by 4 is a lossless cut
// and is left out.
std::vector<ExportTextureReduction> reducedTextures(const ExportBudgetReport& report)
{
    std::vector<ExportTextureReduction> out;
    for (const ExportTextureOutput& t : report.textures) {
        if (t.constant || t.sourceWidth <= 0 || t.sourceHeight <= 0) continue;
        if (t.width >= t.sourceWidth && t.height >= t.sourceHeight) continue;
        out.push_back({t.file, t.sourceWidth, t.sourceHeight, t.width, t.height});
    }
    std::sort(out.begin(), out.end(), [](const ExportTextureReduction& a, const ExportTextureReduction& b) { return a.file < b.file; });
    return out;
}

// A reduction in words, with the share of each side when both sides shrank by the same power of two.
std::string reductionWords(const ExportTextureReduction& r)
{
    std::string out = r.file + " from " + std::to_string(r.fromWidth) + " by " + std::to_string(r.fromHeight) + " to " +
                      std::to_string(r.toWidth) + " by " + std::to_string(r.toHeight);
    if (r.toWidth > 0 && r.toHeight > 0 && r.fromWidth % r.toWidth == 0 && r.fromHeight % r.toHeight == 0 &&
        r.fromWidth / r.toWidth == r.fromHeight / r.toHeight) {
        const int factor = r.fromWidth / r.toWidth;
        if (factor > 1) out += " (each side divided by " + std::to_string(factor) + ")";
    }
    return out;
}

// What the export did with its pictures of one colour, as a sentence that starts with a space, or nothing when there
// were none: the file carries some as material values (a GLB) and writes the others as 4 by 4 pictures.
static std::string constantPicturesWords(const ExportBudgetReport& report)
{
    long long values = 0;
    long long pictures = 0;
    for (const ExportTextureOutput& t : report.textures) {
        if (!t.constant) continue;
        if (t.value) {
            ++values;
        } else {
            ++pictures;
        }
    }
    if (values + pictures == 0) return {};
    const std::string subject = values + pictures == 1 ? " 1 picture of one colour was written as " :
                                " " + std::to_string(values + pictures) + " pictures of one colour were written as ";
    if (pictures == 0) return subject + (values == 1 ? "a material value" : "material values") + ", with nothing lost.";
    if (values == 0) return subject + "4 by 4 pixels, with nothing lost.";
    return " " + std::to_string(values + pictures) + " pictures of one colour were written without loss: " + std::to_string(values) +
           (values == 1 ? " as a material value and " : " as material values and ") + std::to_string(pictures) + " as 4 by 4 pixels.";
}

// Measures one export against the budget.
ExportBudgetReport measureExportBudget(const ExportBudget& budget, const ExportWorkerOutput& output,
                                       const ExportMaterialSet* materials)
{
    ExportBudgetReport report;
    report.budget = budget;
    if (materials) {
        for (const ExportMaterial& m : materials->materials) {
            if (m.asset.empty()) {
                ++report.materials;
                report.materialNames.push_back(m.name.empty() ? m.key : m.name);
            } else {
                ++report.furnitureMaterials;
            }
        }
        std::sort(report.materialNames.begin(), report.materialNames.end());
    }

    for (const ExportFileOutput& file : output.files) {
        if (file.meshes.empty()) {
            report.slotCount += file.slotCount;
            if (file.slotCount > report.maxMeshSlots) {
                report.maxMeshSlots = file.slotCount;
                report.maxSlotsMesh = file.file;
            }
            continue;
        }
        for (const ExportMeshOutput& mesh : file.meshes) countMesh(report, mesh);
    }

    report.textures = output.textureFiles;
    std::sort(report.textures.begin(), report.textures.end(),
              [](const ExportTextureOutput& a, const ExportTextureOutput& b) { return a.file < b.file; });
    for (const ExportTextureOutput& t : report.textures) {
        report.textureBytes += t.bytes;
        if (t.packed.empty() || t.packedSourcePixels <= 0) continue;
        const long long packedPixels = static_cast<long long>(t.width) * t.height;
        report.ormSavedBytes += std::max(0LL, textureMemoryBytes(t.packedSourcePixels) - textureMemoryBytes(packedPixels));
    }

    report.drawnTriangles = output.triangles;
    report.uniqueTriangles = output.triangles;
    if (output.instances) {
        for (const ExportInstanceMesh& mesh : output.instances->meshes) {
            countMesh(report, mesh.mesh);
            report.drawnTriangles += mesh.mesh.triangles * static_cast<long long>(mesh.placements.size());
            report.uniqueTriangles += mesh.mesh.triangles;
            report.placements += static_cast<int>(mesh.placements.size());
            ++report.instanceMeshes;
        }
    }

    report.items = output.items;
    std::stable_sort(report.items.begin(), report.items.end(), [](const ExportItemOutput& a, const ExportItemOutput& b) {
        if (a.triangles != b.triangles) return a.triangles > b.triangles;
        return a.name < b.name;
    });
    report.hiddenFacesRemoved = output.hiddenFacesRemoved;
    report.culledProps = output.culledProps;
    report.farOutput = output.farOutput;
    report.hiddenTrianglesRemoved = output.hiddenTrianglesRemoved;
    if (output.sheets) report.sheets = *output.sheets;
    report.noCollision = output.noCollision;
    return report;
}

// The budget check: warnings only.
QualityCheckResult budgetCheck(const ExportBudgetReport& report, const ExportShaping& shaping)
{
    QualityCheckResult check;
    check.id = "budget";
    check.name = "Game budget";
    check.phase = QualityPhase::Scene;
    const ExportBudget& budget = report.budget;

    if (report.materials > budget.materials) {
        std::string message = "The building uses " + std::to_string(report.materials) + " materials and the budget is " +
                              std::to_string(budget.materials) + ".";
        if (!report.materialNames.empty()) message += " They are " + joined(report.materialNames) + ".";
        check.findings.push_back({"", "", message});
    }
    if (budget.textureSize) {
        const int cap = *budget.textureSize;
        for (const ExportTextureOutput& t : report.textures) {
            if (t.width > cap || t.height > cap) {
                check.findings.push_back({t.file, "",
                                          "The texture " + t.file + " is " + std::to_string(t.width) + " by " + std::to_string(t.height) +
                                              " pixels and the budget is " + std::to_string(cap) + "."});
            }
        }
    }
    if (report.drawnTriangles > budget.buildingTriangles) {
        check.findings.push_back({"", "",
                                  "The building draws " + triangleWords(report.drawnTriangles) + " triangles and the budget is " +
                                      triangleWords(budget.buildingTriangles) + "."});
    }
    for (const ExportItemOutput& item : report.items) {
        if (item.triangles > budget.itemTriangles) {
            check.findings.push_back({item.name, "",
                                      "The item " + item.name + " has " + std::to_string(item.triangles) +
                                          " triangles and the budget for one item is " + std::to_string(budget.itemTriangles) + "."});
        }
    }
    for (const PerformanceOver& over : performanceOver(report.performance, budget)) {
        check.findings.push_back({"", "", over.message});
    }
    if (shaping.maxMeshSlots > 0 && report.maxMeshSlots > shaping.maxMeshSlots) {
        check.findings.push_back({report.maxSlotsMesh, "",
                                  "The mesh " + report.maxSlotsMesh + " has " + std::to_string(report.maxMeshSlots) +
                                      " material slots and the most allowed is " + std::to_string(shaping.maxMeshSlots) + "."});
    }

    if (check.findings.empty()) {
        check.status = QualityStatus::Pass;
        check.message = "Within the game budget: " + std::to_string(report.materials) + " of " + std::to_string(budget.materials) +
                        " materials, " + triangleWords(report.drawnTriangles) + " of " + triangleWords(budget.buildingTriangles) +
                        " triangles.";
    } else {
        check.status = QualityStatus::Warning;
        check.message = std::to_string(check.findings.size()) + (check.findings.size() == 1 ? " thing is" : " things are") +
                        " over the game budget.";
    }
    const std::size_t reduced = reducedTextures(report).size();
    if (reduced == 1) {
        check.message += " The texture caps made 1 texture smaller.";
    } else if (reduced > 1) {
        check.message += " The texture caps made " + std::to_string(reduced) + " textures smaller.";
    }
    check.message += constantPicturesWords(report);
    return check;
}

// The budget in the report's form.
Json exportBudgetToJson(const ExportBudgetReport& report)
{
    const ExportBudget& b = report.budget;
    Json textures = Json::array();
    for (const ExportTextureOutput& t : report.textures) {
        Json entry = Json{{"file", t.file},
                          {"width", t.width},
                          {"height", t.height},
                          {"source_width", t.sourceWidth},
                          {"source_height", t.sourceHeight},
                          {"bytes", t.bytes},
                          {"packed", t.packed}};
        if (!t.packed.empty() && t.packedSourcePixels > 0) entry["source_pixels"] = t.packedSourcePixels;
        if (t.constant) entry["constant"] = true;
        if (t.value) entry["value"] = true;
        if (!t.partKind.empty()) entry["part_kind"] = t.partKind;
        if (!t.hash.empty()) entry["hash"] = t.hash;
        if (!t.sourceHash.empty()) entry["source_hash"] = t.sourceHash;
        if (t.reused) entry["reused"] = true;
        textures.push_back(std::move(entry));
    }
    Json items = Json::array();
    for (const ExportItemOutput& i : report.items) {
        items.push_back(Json{{"name", i.name},
                             {"kind", i.kind},
                             {"placed", i.placed},
                             {"instanced", i.instanced},
                             {"small", i.smallItem},
                             {"triangles", i.triangles}});
    }
    Json json = Json::object();
    json["limits"] = Json{{"materials", b.materials},
                          {"texture_size", b.textureSize ? Json(*b.textureSize) : Json(nullptr)},
                          {"small_item_texture_size", b.smallItemTextureSize ? Json(*b.smallItemTextureSize) : Json(nullptr)},
                          {"building_triangles", b.buildingTriangles},
                          {"item_triangles", b.itemTriangles}};
    if (b.drawCalls) json["limits"]["draw_calls"] = *b.drawCalls;
    if (b.textureMemory) json["limits"]["texture_memory_bytes"] = *b.textureMemory;
    if (b.lights) json["limits"]["lights"] = *b.lights;
    if (b.shadowLights) json["limits"]["shadow_lights"] = *b.shadowLights;
    if (Json v = partTextureBudgetToJson(b.partTextures); !v.is_null()) json["limits"]["part_textures"] = std::move(v);
    if (Json v = lightBudgetToJson(b.lightBudget); !v.is_null()) json["limits"]["light_budget"] = std::move(v);
    if (Json v = cullBudgetToJson(b.cull); !v.is_null()) json["limits"]["cull"] = std::move(v);
    if (Json v = farProxyBudgetToJson(b.farProxy); !v.is_null()) json["limits"]["far_proxy"] = std::move(v);
    if (!report.target.empty() && report.target != "full") json["target"] = report.target;
    json["materials"] = report.materials;
    json["material_names"] = report.materialNames;
    json["furniture_materials"] = report.furnitureMaterials;
    json["slots"] = report.slotCount;
    json["max_mesh_slots"] = report.maxMeshSlots;
    json["max_slots_mesh"] = report.maxSlotsMesh;
    json["textures"] = std::move(textures);
    json["texture_bytes"] = report.textureBytes;
    json["drawn_triangles"] = report.drawnTriangles;
    json["unique_triangles"] = report.uniqueTriangles;
    json["items"] = std::move(items);
    json["instance_meshes"] = report.instanceMeshes;
    json["placements"] = report.placements;
    json["hidden_faces_removed"] = report.hiddenFacesRemoved;
    json["hidden_triangles_removed"] = report.hiddenTrianglesRemoved;
    Json reduced = Json::array();
    for (const ExportTextureReduction& r : reducedTextures(report)) {
        reduced.push_back(Json{{"file", r.file}, {"from", Json::array({r.fromWidth, r.fromHeight})}, {"to", Json::array({r.toWidth, r.toHeight})}});
    }
    if (!reduced.empty()) json["reduced"] = std::move(reduced);
    const bool packedAny = std::any_of(report.textures.begin(), report.textures.end(),
                                       [](const ExportTextureOutput& t) { return !t.packed.empty(); });
    if (packedAny) json["orm_saved_bytes"] = report.ormSavedBytes;
    if (report.performance.measured) json["performance"] = performanceToJson(report.performance, b);
    if (report.lightBudget.enabled) json["light_budget"] = lightBudgetOutcomeToJson(report.lightBudget);
    if (report.culledProps > 0) json["culled_props"] = report.culledProps;
    if (report.farOutput) {
        json["far_proxy"] = Json{{"file", report.farOutput->file},
                                 {"texture", report.farOutput->texture},
                                 {"texture_size", report.farOutput->textureSize},
                                 {"triangles", report.farOutput->triangles},
                                 {"source_triangles", report.farOutput->sourceTriangles},
                                 {"distance", report.farOutput->distance}};
    }
    if (!report.sheets.is_null()) json["sheets"] = report.sheets;
    if (!report.noCollision.empty()) json["no_collision"] = report.noCollision;
    return json;
}

// Reads the budget back.
std::optional<ExportBudgetReport> exportBudgetFromJson(const Json& json, Status& status)
{
    status = {};
    if (json.is_null() || json.is_discarded()) return std::nullopt;
    const auto bad = [&](const std::string& where) {
        status = fail(ErrorCode::BadFile, "The budget in the export report is not valid: the field " + where + " is missing or has the wrong type.", where);
        return std::optional<ExportBudgetReport>();
    };
    if (!json.is_object()) return bad("/budget");
    try {
        const auto member = [](const Json& object, const char* key, const std::string& where) -> const Json& {
            if (!object.is_object() || !object.contains(key)) throw std::string(where + "/" + key);
            return object[key];
        };
        const auto whole = [&](const Json& object, const char* key, const std::string& where) -> long long {
            const Json& v = member(object, key, where);
            if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string(where + "/" + key);
            return v.get<long long>();
        };
        const auto text = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto flag = [&](const Json& object, const char* key, const std::string& where) -> bool {
            const Json& v = member(object, key, where);
            if (!v.is_boolean()) throw std::string(where + "/" + key);
            return v.get<bool>();
        };
        const auto array = [&](const Json& object, const char* key, const std::string& where) -> const Json& {
            const Json& v = member(object, key, where);
            if (!v.is_array()) throw std::string(where + "/" + key);
            return v;
        };

        const auto cap = [&](const Json& object, const char* key, const std::string& where) -> std::optional<int> {
            if (member(object, key, where).is_null()) return std::nullopt;
            return static_cast<int>(whole(object, key, where));
        };

        ExportBudgetReport report;
        const Json& limits = member(json, "limits", "/budget");
        report.budget.materials = static_cast<int>(whole(limits, "materials", "/budget/limits"));
        report.budget.textureSize = cap(limits, "texture_size", "/budget/limits");
        report.budget.smallItemTextureSize = cap(limits, "small_item_texture_size", "/budget/limits");
        if (json.contains("target")) report.target = text(json, "target", "/budget");
        report.budget.buildingTriangles = whole(limits, "building_triangles", "/budget/limits");
        report.budget.itemTriangles = whole(limits, "item_triangles", "/budget/limits");
        if (limits.contains("draw_calls")) report.budget.drawCalls = static_cast<int>(whole(limits, "draw_calls", "/budget/limits"));
        if (limits.contains("texture_memory_bytes")) report.budget.textureMemory = whole(limits, "texture_memory_bytes", "/budget/limits");
        if (limits.contains("lights")) report.budget.lights = static_cast<int>(whole(limits, "lights", "/budget/limits"));
        if (limits.contains("shadow_lights")) report.budget.shadowLights = static_cast<int>(whole(limits, "shadow_lights", "/budget/limits"));
        const auto choice = [&](const char* key, auto&& read) {
            if (!limits.contains(key)) return;
            if (const Status s = read(limits[key]); !s.ok()) throw std::string(std::string("/budget/limits/") + key);
        };
        choice("part_textures", [&](const Json& v) { return partTextureBudgetFromJson(v, report.budget.partTextures); });
        choice("light_budget", [&](const Json& v) { return lightBudgetFromJson(v, report.budget.lightBudget); });
        choice("cull", [&](const Json& v) { return cullBudgetFromJson(v, report.budget.cull); });
        choice("far_proxy", [&](const Json& v) { return farProxyBudgetFromJson(v, report.budget.farProxy); });
        report.materials = static_cast<int>(whole(json, "materials", "/budget"));
        if (json.contains("material_names")) {
            for (const Json& name : array(json, "material_names", "/budget")) {
                if (!name.is_string()) throw std::string("/budget/material_names");
                report.materialNames.push_back(name.get<std::string>());
            }
        }
        report.furnitureMaterials = static_cast<int>(whole(json, "furniture_materials", "/budget"));
        report.slotCount = static_cast<int>(whole(json, "slots", "/budget"));
        report.maxMeshSlots = static_cast<int>(whole(json, "max_mesh_slots", "/budget"));
        report.maxSlotsMesh = text(json, "max_slots_mesh", "/budget");
        const Json& textures = array(json, "textures", "/budget");
        for (std::size_t i = 0; i < textures.size(); ++i) {
            const std::string where = "/budget/textures/" + std::to_string(i);
            ExportTextureOutput t;
            t.file = text(textures[i], "file", where);
            t.width = static_cast<int>(whole(textures[i], "width", where));
            t.height = static_cast<int>(whole(textures[i], "height", where));
            t.sourceWidth = static_cast<int>(whole(textures[i], "source_width", where));
            t.sourceHeight = static_cast<int>(whole(textures[i], "source_height", where));
            t.bytes = whole(textures[i], "bytes", where);
            for (const Json& channel : array(textures[i], "packed", where)) {
                if (!channel.is_string()) throw std::string(where + "/packed");
                t.packed.push_back(channel.get<std::string>());
            }
            if (textures[i].contains("source_pixels")) t.packedSourcePixels = whole(textures[i], "source_pixels", where);
            if (textures[i].contains("constant")) t.constant = flag(textures[i], "constant", where);
            if (textures[i].contains("value")) t.value = flag(textures[i], "value", where);
            if (textures[i].contains("part_kind")) t.partKind = text(textures[i], "part_kind", where);
            if (textures[i].contains("hash")) t.hash = text(textures[i], "hash", where);
            if (textures[i].contains("source_hash")) t.sourceHash = text(textures[i], "source_hash", where);
            if (textures[i].contains("reused")) t.reused = flag(textures[i], "reused", where);
            report.textures.push_back(std::move(t));
        }
        report.textureBytes = whole(json, "texture_bytes", "/budget");
        report.drawnTriangles = whole(json, "drawn_triangles", "/budget");
        report.uniqueTriangles = whole(json, "unique_triangles", "/budget");
        const Json& items = array(json, "items", "/budget");
        for (std::size_t i = 0; i < items.size(); ++i) {
            const std::string where = "/budget/items/" + std::to_string(i);
            ExportItemOutput item;
            item.name = text(items[i], "name", where);
            item.kind = text(items[i], "kind", where);
            item.placed = static_cast<int>(whole(items[i], "placed", where));
            item.instanced = flag(items[i], "instanced", where);
            item.smallItem = flag(items[i], "small", where);
            item.triangles = whole(items[i], "triangles", where);
            report.items.push_back(std::move(item));
        }
        report.instanceMeshes = static_cast<int>(whole(json, "instance_meshes", "/budget"));
        report.placements = static_cast<int>(whole(json, "placements", "/budget"));
        report.hiddenFacesRemoved = whole(json, "hidden_faces_removed", "/budget");
        if (json.contains("hidden_triangles_removed")) report.hiddenTrianglesRemoved = whole(json, "hidden_triangles_removed", "/budget");
        if (json.contains("orm_saved_bytes")) report.ormSavedBytes = whole(json, "orm_saved_bytes", "/budget");
        if (json.contains("performance")) {
            Status performanceStatus;
            if (const auto performance = performanceFromJson(json["performance"], performanceStatus)) {
                report.performance = *performance;
            } else if (!performanceStatus.ok()) {
                throw performanceStatus.where.empty() ? std::string("/budget/performance") : "/budget" + performanceStatus.where;
            }
        }
        if (json.contains("light_budget")) {
            Status lightStatus;
            report.lightBudget = lightBudgetOutcomeFromJson(json["light_budget"], lightStatus);
            if (!lightStatus.ok()) throw lightStatus.where;
        }
        if (json.contains("culled_props")) report.culledProps = whole(json, "culled_props", "/budget");
        if (json.contains("far_proxy")) {
            const Json& found = json["far_proxy"];
            ExportFarOutput farFound;
            farFound.file = text(found, "file", "/budget/far_proxy");
            farFound.texture = text(found, "texture", "/budget/far_proxy");
            farFound.textureSize = static_cast<int>(whole(found, "texture_size", "/budget/far_proxy"));
            farFound.triangles = whole(found, "triangles", "/budget/far_proxy");
            farFound.sourceTriangles = whole(found, "source_triangles", "/budget/far_proxy");
            if (found.contains("distance") && found["distance"].is_number()) farFound.distance = found["distance"].get<double>();
            report.farOutput = std::move(farFound);
        }
        if (json.contains("sheets")) {
            if (!json["sheets"].is_object()) throw std::string("/budget/sheets");
            report.sheets = json["sheets"];
        }
        if (json.contains("no_collision")) {
            if (!json["no_collision"].is_array()) return bad("/budget/no_collision");
            for (const Json& name : json["no_collision"]) {
                if (!name.is_string()) return bad("/budget/no_collision");
                report.noCollision.push_back(name.get<std::string>());
            }
        }
        return report;
    } catch (const std::string& where) {
        return bad(where);
    }
}

// The placements file.
Json exportInstancesToJson(const ExportInstancesOutput& instances, std::string_view building)
{
    std::vector<const ExportInstanceMesh*> meshes;
    for (const ExportInstanceMesh& mesh : instances.meshes) meshes.push_back(&mesh);
    std::sort(meshes.begin(), meshes.end(), [](const ExportInstanceMesh* a, const ExportInstanceMesh* b) { return a->mesh.name < b->mesh.name; });

    Json list = Json::array();
    for (const ExportInstanceMesh* mesh : meshes) {
        struct Placed {
            const ExportPlacement* placement;
            std::array<double, 16> matrix;
        };
        std::vector<Placed> placed;
        for (const ExportPlacement& p : mesh->placements) {
            Placed entry{&p, {}};
            for (std::size_t i = 0; i < 16; ++i) entry.matrix[i] = rounded(p.matrix[i]);
            placed.push_back(entry);
        }
        std::sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) {
            if (a.placement->id != b.placement->id) return a.placement->id < b.placement->id;
            return a.matrix < b.matrix;
        });
        Json placements = Json::array();
        for (const Placed& p : placed) {
            Json matrix = Json::array();
            for (const double v : p.matrix) matrix.push_back(v);
            placements.push_back(Json{{"id", p.placement->id.empty() ? Json(nullptr) : Json(p.placement->id)},
                                      {"group", p.placement->group},
                                      {"matrix", std::move(matrix)}});
        }
        Json entry = Json{{"mesh", mesh->mesh.name},
                          {"asset", mesh->asset},
                          {"kind", mesh->kind},
                          {"mirrored", mesh->mirrored},
                          {"slots", mesh->mesh.slotCount},
                          {"triangles", mesh->mesh.triangles},
                          {"placements", std::move(placements)}};
        if (mesh->cullDistance > 0.0) entry["cull_distance"] = rounded(mesh->cullDistance);
        list.push_back(std::move(entry));
    }
    Json json = Json::object();
    json["format"] = std::string(kExportInstancesFormat);
    json["version"] = kExportInstancesVersion;
    json["building"] = std::string(building);
    json["file"] = instances.file;
    json["frame"] = Json{{"units", "metres"}, {"up", "z"}};
    json["meshes"] = std::move(list);
    return json;
}

namespace {

// The counts keys of one side of an export's weight, in file order, with the field each fills.
std::vector<std::pair<const char*, long long>> weightCountValues(const ExportWeightCounts& c)
{
    return {{"meshes", c.meshes}, {"objects", c.objects}, {"stored_triangles", c.storedTriangles}, {"slots", c.materialSlots},
            {"textures", c.textures}, {"texture_bytes", c.textureBytes}, {"texture_memory", c.textureMemory}};
}

// The cuts keys of an export's weight, in file order, with their numbers.
std::vector<std::pair<const char*, long long>> weightCutValues(const ExportWeightCuts& c)
{
    return {{"shared_meshes", c.sharedMeshes}, {"merged_slots", c.mergedSlots},
            {"constant_textures", c.constantTextures}, {"grey_textures", c.greyTextures},
            {"opaque_alpha_dropped", c.opaqueAlphaDropped}, {"duplicate_textures", c.duplicateTextures},
            {"duplicate_faces", c.duplicateFaces}, {"unused_uv_layers", c.unusedUvLayers},
            {"unused_colour_layers", c.unusedColourLayers}, {"packed_orm", c.packedOrm}};
}

// Reads a whole number of at least 0, throwing where it is when it is not one.
long long weightNumber(const Json& object, const char* key, const std::string& where, bool required)
{
    if (!object.contains(key)) {
        if (required) throw std::string(where + "/" + key);
        return 0;
    }
    const Json& v = object[key];
    if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string(where + "/" + key);
    return v.get<long long>();
}

// Reads one side of the weight.
ExportWeightCounts weightCountsFromJson(const Json& json, const std::string& where)
{
    if (!json.is_object()) throw where;
    ExportWeightCounts c;
    c.meshes = static_cast<int>(weightNumber(json, "meshes", where, true));
    c.objects = static_cast<int>(weightNumber(json, "objects", where, true));
    c.storedTriangles = weightNumber(json, "stored_triangles", where, true);
    c.materialSlots = static_cast<int>(weightNumber(json, "slots", where, true));
    c.textures = static_cast<int>(weightNumber(json, "textures", where, true));
    c.textureBytes = weightNumber(json, "texture_bytes", where, true);
    c.textureMemory = weightNumber(json, "texture_memory", where, true);
    return c;
}

}

// Writes an export's weight.
Json exportWeightToJson(const ExportWeight& weight)
{
    const auto counts = [](const ExportWeightCounts& c) {
        Json json = Json::object();
        for (const auto& [key, value] : weightCountValues(c)) json[key] = value;
        return json;
    };
    Json cuts = Json::object();
    for (const auto& [key, value] : weightCutValues(weight.cuts)) cuts[key] = value;
    Json json = Json::object();
    json["before"] = counts(weight.before);
    json["after"] = counts(weight.after);
    json["cuts"] = std::move(cuts);
    json["file_bytes"] = weight.fileBytes;
    return json;
}

// Reads an export's weight back.
std::optional<ExportWeight> exportWeightFromJson(const Json& json, Status& status)
{
    status = {};
    if (json.is_null() || json.is_discarded()) return std::nullopt;
    try {
        if (!json.is_object()) throw std::string("");
        ExportWeight weight;
        if (!json.contains("before")) throw std::string("/before");
        if (!json.contains("after")) throw std::string("/after");
        weight.before = weightCountsFromJson(json["before"], "/before");
        weight.after = weightCountsFromJson(json["after"], "/after");
        if (json.contains("cuts")) {
            const Json& cuts = json["cuts"];
            if (!cuts.is_object()) throw std::string("/cuts");
            ExportWeightCuts& c = weight.cuts;
            c.sharedMeshes = static_cast<int>(weightNumber(cuts, "shared_meshes", "/cuts", false));
            c.mergedSlots = static_cast<int>(weightNumber(cuts, "merged_slots", "/cuts", false));
            c.constantTextures = static_cast<int>(weightNumber(cuts, "constant_textures", "/cuts", false));
            c.greyTextures = static_cast<int>(weightNumber(cuts, "grey_textures", "/cuts", false));
            c.opaqueAlphaDropped = static_cast<int>(weightNumber(cuts, "opaque_alpha_dropped", "/cuts", false));
            c.duplicateTextures = static_cast<int>(weightNumber(cuts, "duplicate_textures", "/cuts", false));
            c.duplicateFaces = weightNumber(cuts, "duplicate_faces", "/cuts", false);
            c.unusedUvLayers = static_cast<int>(weightNumber(cuts, "unused_uv_layers", "/cuts", false));
            c.unusedColourLayers = static_cast<int>(weightNumber(cuts, "unused_colour_layers", "/cuts", false));
            c.packedOrm = static_cast<int>(weightNumber(cuts, "packed_orm", "/cuts", false));
        }
        weight.fileBytes = weightNumber(json, "file_bytes", "", false);
        return weight;
    } catch (const std::string& where) {
        status = fail(ErrorCode::BadFile, "The export weight is not valid: the field " + (where.empty() ? std::string("weight") : where) +
                                              " is missing or has the wrong type.", where);
        return std::nullopt;
    }
}

}
