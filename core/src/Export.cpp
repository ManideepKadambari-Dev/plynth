#include "plynth/core/Export.h"

#include "BuildLockFiles.h"
#include "BuiltPlan.h"
#include "FileIo.h"

#include "plynth/core/Build.h"
#include "plynth/core/BuildJob.h"
#include "plynth/core/ExportAssembly.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/ExportFormat.h"
#include "plynth/core/ExportMaterials.h"
#include "plynth/core/GameplayData.h"
#include "plynth/core/IesProfiles.h"
#include "plynth/core/JobProgress.h"
#include "plynth/core/PathLength.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/LicensedItems.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"
#include "plynth/core/QualityTargets.h"
#include "plynth/core/native/NativeExport.h"

#include <nlohmann/json.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {




// A path in the file form, or null when empty.
Json pathOrNull(const fs::path& path)
{
    return path.empty() ? Json(nullptr) : Json(pathToUtf8(path));
}

// The error code with this stable name. None when unknown.
ErrorCode errorCodeFromName(std::string_view name)
{
    for (const ErrorCode code : allErrorCodes()) {
        if (errorCodeName(code) == name) return code;
    }
    return ErrorCode::None;
}






// Reads the export report in a folder.
ExportReportRead readExportReportFrom(const fs::path& folder);



}

// projectFolder / "export".
fs::path exportFolder(const fs::path& projectFolder)
{
    return projectFolder / pathFromUtf8(kExportFolderName);
}

// "preparing", "building", "finishing" or "done".
std::string_view exportStageName(ExportStage stage)
{
    switch (stage) {
    case ExportStage::Preparing: return "preparing";
    case ExportStage::Building: return "building";
    case ExportStage::Finishing: return "finishing";
    case ExportStage::Done: return "done";
    }
    return "preparing";
}

namespace {


}

// How many checks failed.
int ExportReport::failCount() const
{
    return static_cast<int>(std::count_if(checks.begin(), checks.end(),
                                          [](const QualityCheckResult& c) { return c.status == QualityStatus::Fail; }));
}

// How many checks gave a warning.
int ExportReport::warningCount() const
{
    return static_cast<int>(std::count_if(checks.begin(), checks.end(),
                                          [](const QualityCheckResult& c) { return c.status == QualityStatus::Warning; }));
}

// How many checks broke while they ran.
int ExportReport::errorCount() const
{
    return static_cast<int>(std::count_if(checks.begin(), checks.end(),
                                          [](const QualityCheckResult& c) { return c.status == QualityStatus::Error; }));
}

// Says whether no check failed.
bool ExportReport::passed() const
{
    return failCount() == 0;
}

namespace {


}

// The report in the file form.
Json exportReportToJson(const ExportReport& report)
{
    Json json = Json::object();
    json["format"] = std::string(kExportReportFormat);
    json["version"] = kExportReportVersion;
    json["ok"] = report.status.ok();
    if (report.status.ok()) {
        json["error"] = nullptr;
    } else {
        Json error = Json::object();
        error["code"] = std::string(errorCodeName(report.status.code));
        error["message"] = report.status.message;
        error["worker_code"] = report.errorCode.empty() ? Json(nullptr) : Json(report.errorCode);
        json["error"] = std::move(error);
    }
    json["exported"] = report.exported;
    json["checked_only"] = report.checkedOnly;
    json["forced"] = report.forced;
    json["overridden"] = report.overridden;
    json["job_id"] = report.jobId;
    json["started_at"] = formatSessionTime(report.startedAt);
    json["elapsed_ms"] = report.elapsedMs;
    json["exporter"] = report.exporter;
    json["profile"] = std::string(exportProfileName(report.profile));
    json["plan_fingerprint"] = report.planFingerprint;
    json["build_fingerprint"] = report.buildFingerprint.empty() ? Json(nullptr) : Json(report.buildFingerprint);

    Json outputs = Json::object();
    Json files = Json::array();
    for (const ExportFileOutput& f : report.fileOutputs) {
        Json entry = Json::object();
        entry["group"] = f.group;
        if (!f.name.empty()) entry["name"] = f.name;
        entry["file"] = f.file;
        entry["objects"] = f.objects;
        entry["triangles"] = f.triangles;
        if (f.slotCount > 0) entry["slots"] = f.slotCount;
        if (!f.role.empty()) entry["role"] = f.role;
        if (!f.hash.empty()) entry["hash"] = f.hash;
        if (f.reused) entry["reused"] = true;
        if (!f.meshes.empty()) {
            Json meshes = Json::array();
            for (const ExportMeshOutput& mesh : f.meshes) {
                Json entry = Json{{"name", mesh.name},
                                  {"slots", mesh.slotCount},
                                  {"triangles", mesh.triangles},
                                  {"translucent", mesh.translucent}};
                if (!mesh.hash.empty()) entry["hash"] = mesh.hash;
                if (!mesh.slotNames.empty()) entry["slot_names"] = mesh.slotNames;
                if (!mesh.collision.empty()) entry["collision"] = mesh.collision;
                if (!mesh.zone.empty()) entry["zone"] = mesh.zone;
                meshes.push_back(std::move(entry));
            }
            entry["meshes"] = std::move(meshes);
        }
        files.push_back(std::move(entry));
    }
    outputs["files"] = std::move(files);
    outputs["textures_folder"] = pathOrNull(report.texturesFolder);
    outputs["texture_count"] = report.textureCount;
    outputs["report_file"] = pathToUtf8(report.reportFile);
    json["outputs"] = std::move(outputs);

    json["objects"] = report.objects;
    json["triangles"] = report.triangles;
    json["collision_objects"] = report.collisionObjects;

    Json checks = Json::array();
    for (const QualityCheckResult& c : report.checks) {
        Json findings = Json::array();
        for (const QualityFinding& f : c.findings) {
            findings.push_back(Json{{"object", f.object.empty() ? Json(nullptr) : Json(f.object)},
                                    {"plan_id", f.planId.empty() ? Json(nullptr) : Json(f.planId)},
                                    {"message", f.message}});
        }
        checks.push_back(Json{{"id", c.id},
                              {"name", c.name},
                              {"phase", std::string(qualityPhaseName(c.phase))},
                              {"status", std::string(qualityStatusName(c.status))},
                              {"message", c.message},
                              {"findings", std::move(findings)}});
    }
    json["quality"] = Json{{"passed", report.passed()},
                           {"fail_count", report.failCount()},
                           {"warning_count", report.warningCount()},
                           {"checks", std::move(checks)}};
    if (report.errorCount() > 0) json["quality"]["error_count"] = report.errorCount();

    json["groups"] = Json{{"empty", report.emptyGroups}, {"notes", report.groupNotes}};
    Json kit = Json::object();
    kit["asked"] = report.kit.asked;
    kit["written"] = report.kit.written;
    kit["skipped"] = report.kit.skipped.empty() ? Json(nullptr) : Json(report.kit.skipped);
    kit["file"] = pathOrNull(report.kit.file);
    kit["layout_file"] = pathOrNull(report.kit.layoutFile);
    kit["pieces"] = report.kit.pieces;
    kit["placements"] = report.kit.placements;
    kit["triangles"] = report.kit.triangles;
    kit["bundle"] = report.kit.bundle;
    json["kit"] = std::move(kit);
    Json gameplay = Json::object();
    gameplay["enabled"] = report.gameplay.enabled;
    gameplay["file"] = pathOrNull(report.gameplay.file);
    gameplay["rooms"] = report.gameplay.rooms;
    gameplay["doors"] = report.gameplay.doors;
    gameplay["lights"] = report.gameplay.lights;
    json["gameplay"] = std::move(gameplay);
    Json licenses = Json::object();
    licenses["enabled"] = report.licenses.enabled;
    licenses["written"] = report.licenses.written;
    licenses["reason"] = report.licenses.reason.empty() ? Json(nullptr) : Json(report.licenses.reason);
    licenses["json_file"] = pathOrNull(report.licenses.jsonFile);
    licenses["text_file"] = pathOrNull(report.licenses.textFile);
    licenses["items"] = report.licenses.items;
    licenses["warnings"] = report.licenses.warnings;
    json["licenses"] = std::move(licenses);
    Json usedSlots = Json::array();
    for (const UsedPartSlot& slot : report.partSlots) {
        Json used{{"name", slot.name}, {"base", slot.base}, {"object", slot.object}};
        if (!slot.label.empty()) used["label"] = slot.label;
        usedSlots.push_back(std::move(used));
    }
    json["part_slots"] = std::move(usedSlots);
    json["lightmap_meshes"] = report.lightmapMeshes;
    json["lod_meshes"] = report.lodMeshes;
    json["lod_files"] = report.lodFiles;
    if (!report.lodTriangles.empty()) json["lod_triangles"] = report.lodTriangles;
    json["materials_file"] = pathOrNull(report.materialsFile);
    json["budget"] = exportBudgetToJson(report.budget);
    json["instances_file"] = pathOrNull(report.instancesFile);
    json["instances_data"] = pathOrNull(report.instancesData);
    if (!report.assemblyFile.empty()) json["assembly_file"] = pathToUtf8(report.assemblyFile);
    if (!report.exteriorFile.empty()) {
        json["exterior"] = Json{{"file", pathToUtf8(report.exteriorFile)}, {"data", pathToUtf8(report.exteriorData)},
                                {"triangles", report.exteriorTriangles}, {"back_planes", report.exteriorBackPlanes}};
    }
    if (report.interiorSplit) {
        json["interior_split"] = Json{{"inside_triangles", report.interiorSplit->insideTriangles},
                                      {"outside_triangles", report.interiorSplit->outsideTriangles},
                                      {"split_objects", report.interiorSplit->splitObjects},
                                      {"inside_openings", report.interiorSplit->insideOpenings}};
    }
    if (report.interiors) {
        const ExportInteriors& rooms = *report.interiors;
        Json interiors = Json{{"rooms", rooms.rooms}, {"atlas", rooms.atlas.empty() ? Json(nullptr) : Json(rooms.atlas)}};
        if (rooms.rooms > 0) {
            interiors["columns"] = rooms.columns;
            interiors["rows"] = rooms.rows;
            interiors["room_size"] = Json::array({rooms.roomSize[0], rooms.roomSize[1], rooms.roomSize[2]});
            interiors["file"] = pathToUtf8(rooms.file);
        }
        json["interiors"] = std::move(interiors);
    }
    if (report.roomColour) json["room_colour"] = *report.roomColour;
    if (report.shellOnly) {
        json["shell_only"] = Json{{"triangles", report.shellOnly->triangles},
                                  {"meshes", report.shellOnly->meshes},
                                  {"textures", report.shellOnly->textures},
                                  {"back_planes", report.shellOnly->backPlanes},
                                  {"left_out_triangles", report.shellOnly->leftOutTriangles}};
    }
    if (!report.partsData.empty()) {
        Json assets = Json::array();
        for (const ExportPartsAsset& a : report.partsAssets) {
            Json materials = Json::object();
            for (const auto& [slot, id] : a.materials) materials[slot] = id;
            assets.push_back(Json{{"asset", a.asset}, {"variant", a.variant}, {"hidden_parts", a.hiddenParts}, {"materials", std::move(materials)}});
        }
        json["parts"] = Json{{"file", pathToUtf8(report.partsData)}, {"placements", report.partsPlacements}, {"assets", std::move(assets)}};
    }
    if (report.kept) json["kept"] = true;
    if (report.reusedFiles > 0) json["reused_files"] = report.reusedFiles;
    if (report.reusedTextures > 0) json["reused_textures"] = report.reusedTextures;
    if (report.format != kFbxFormatId) json["file_format"] = report.format;
    if (report.embedded) json["embedded"] = true;
    if (!report.formatNotes.empty()) json["format_notes"] = report.formatNotes;
    if (report.weight) json["weight"] = exportWeightToJson(*report.weight);
    if (!report.linkBundleFile.empty()) json["link_bundle_file"] = pathToUtf8(report.linkBundleFile);

    Json steps = Json::array();
    for (const BuildStepTime& s : report.steps) steps.push_back(Json{{"step", s.step}, {"ms", s.ms}});
    json["steps"] = std::move(steps);
    return json;
}

// Reads export/export_report.json.
ExportReportRead readExportReport(const fs::path& projectFolder)
{
    return readExportReportFrom(exportFolder(projectFolder));
}

ExportReportRead readExportReportIn(const fs::path& folder)
{
    return readExportReportFrom(folder);
}

namespace {

// Reads export_report.json in an export folder; the files it lists are in that folder.
ExportReportRead readExportReportFrom(const fs::path& folder)
{
    ExportReportRead result;
    const fs::path file = folder / pathFromUtf8(kExportReportFileName);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "There is no export report in " + pathToUtf8(folder) + ".");
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The export report " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    const Json json = Json::parse(in, nullptr, false);
    const auto bad = [&](const std::string& why, const std::string& where) {
        result.status = fail(ErrorCode::BadFile, "The export report is not valid: " + why, where);
        result.report = {};
        return result;
    };
    if (json.is_discarded() || !json.is_object()) return bad("It is not a JSON object.", "");

    try {
        const auto member = [](const Json& object, const char* key, const std::string& where) -> const Json& {
            if (!object.is_object() || !object.contains(key)) throw std::string(where + "/" + key);
            return object[key];
        };
        const auto text = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto optionalText = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (v.is_null()) return {};
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto whole = [&](const Json& object, const char* key, const std::string& where) -> long long {
            const Json& v = member(object, key, where);
            if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string(where + "/" + key);
            return v.get<long long>();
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

        if (text(json, "format", "") != kExportReportFormat) throw std::string("/format");
        if (!json.contains("version") || json["version"] != kExportReportVersion) throw std::string("/version");
        ExportReport& report = result.report;
        if (!flag(json, "ok", "")) {
            const Json& error = member(json, "error", "");
            if (!error.is_object()) throw std::string("/error");
            report.status.code = errorCodeFromName(text(error, "code", "/error"));
            if (report.status.code == ErrorCode::None) throw std::string("/error/code");
            report.status.message = text(error, "message", "/error");
            report.errorCode = optionalText(error, "worker_code", "/error");
        }
        report.exported = flag(json, "exported", "");
        report.checkedOnly = flag(json, "checked_only", "");
        report.forced = flag(json, "forced", "");
        for (const Json& id : array(json, "overridden", "")) {
            if (!id.is_string()) throw std::string("/overridden");
            report.overridden.push_back(id.get<std::string>());
        }
        report.jobId = text(json, "job_id", "");
        const auto time = parseSessionTime(text(json, "started_at", ""));
        if (!time) throw std::string("/started_at");
        report.startedAt = *time;
        report.elapsedMs = whole(json, "elapsed_ms", "");
        report.exporter = text(json, "exporter", "");
        // A report written before profiles came from the Unreal export of that time.
        report.profile = ExportProfile::Unreal;
        if (json.contains("profile")) {
            const auto profile = exportProfileFromName(text(json, "profile", ""));
            if (!profile) throw std::string("/profile");
            report.profile = *profile;
        }
        report.planFingerprint = text(json, "plan_fingerprint", "");
        report.buildFingerprint = optionalText(json, "build_fingerprint", "");

        const Json& outputs = member(json, "outputs", "");
        if (!outputs.is_object()) throw std::string("/outputs");
        const Json& files = array(outputs, "files", "/outputs");
        for (std::size_t i = 0; i < files.size(); ++i) {
            const std::string where = "/outputs/files/" + std::to_string(i);
            ExportFileOutput f;
            f.group = text(files[i], "group", where);
            f.file = text(files[i], "file", where);
            if (files[i].contains("name")) f.name = text(files[i], "name", where);
            f.objects = whole(files[i], "objects", where);
            f.triangles = whole(files[i], "triangles", where);
            if (files[i].contains("slots")) f.slotCount = static_cast<int>(whole(files[i], "slots", where));
            if (files[i].contains("role")) f.role = text(files[i], "role", where);
            if (files[i].contains("hash")) f.hash = text(files[i], "hash", where);
            if (files[i].contains("reused")) f.reused = flag(files[i], "reused", where);
            if (files[i].contains("meshes")) {
                const Json& meshes = array(files[i], "meshes", where);
                for (std::size_t k = 0; k < meshes.size(); ++k) {
                    const std::string at = where + "/meshes/" + std::to_string(k);
                    ExportMeshOutput mesh;
                    mesh.name = text(meshes[k], "name", at);
                    mesh.slotCount = static_cast<int>(whole(meshes[k], "slots", at));
                    mesh.triangles = whole(meshes[k], "triangles", at);
                    mesh.translucent = flag(meshes[k], "translucent", at);
                    if (meshes[k].contains("hash")) mesh.hash = text(meshes[k], "hash", at);
                    if (meshes[k].contains("slot_names")) {
                        const Json& names = array(meshes[k], "slot_names", at);
                        for (const Json& name : names) {
                            if (!name.is_string()) throw std::string(at + "/slot_names");
                            mesh.slotNames.push_back(name.get<std::string>());
                        }
                    }
                    if (meshes[k].contains("collision")) mesh.collision = text(meshes[k], "collision", at);
                    if (meshes[k].contains("zone")) mesh.zone = text(meshes[k], "zone", at);
                    f.meshes.push_back(std::move(mesh));
                }
            }
            report.files.push_back(folder / pathFromUtf8(f.file));
            report.fileOutputs.push_back(std::move(f));
        }
        const std::string textures = optionalText(outputs, "textures_folder", "/outputs");
        if (!textures.empty()) report.texturesFolder = pathFromUtf8(textures);
        report.textureCount = static_cast<int>(whole(outputs, "texture_count", "/outputs"));
        report.reportFile = pathFromUtf8(text(outputs, "report_file", "/outputs"));

        report.objects = whole(json, "objects", "");
        report.triangles = whole(json, "triangles", "");
        report.collisionObjects = whole(json, "collision_objects", "");

        const Json& quality = member(json, "quality", "");
        if (!quality.is_object()) throw std::string("/quality");
        const Json& checks = array(quality, "checks", "/quality");
        for (std::size_t i = 0; i < checks.size(); ++i) {
            const std::string where = "/quality/checks/" + std::to_string(i);
            QualityCheckResult c;
            c.id = text(checks[i], "id", where);
            c.name = text(checks[i], "name", where);
            const auto phase = qualityPhaseFromName(text(checks[i], "phase", where));
            if (!phase) throw std::string(where + "/phase");
            c.phase = *phase;
            const auto status = qualityStatusFromName(text(checks[i], "status", where));
            if (!status) throw std::string(where + "/status");
            c.status = *status;
            c.message = text(checks[i], "message", where);
            const Json& findings = array(checks[i], "findings", where);
            for (std::size_t k = 0; k < findings.size(); ++k) {
                const std::string at = where + "/findings/" + std::to_string(k);
                QualityFinding f;
                f.object = optionalText(findings[k], "object", at);
                f.planId = optionalText(findings[k], "plan_id", at);
                f.message = text(findings[k], "message", at);
                c.findings.push_back(std::move(f));
            }
            report.checks.push_back(std::move(c));
        }
        if (json.contains("groups")) {
            const Json& groups = json["groups"];
            if (!groups.is_object()) throw std::string("/groups");
            for (const Json& id : array(groups, "empty", "/groups")) {
                if (!id.is_string()) throw std::string("/groups/empty");
                report.emptyGroups.push_back(id.get<std::string>());
            }
            for (const Json& note : array(groups, "notes", "/groups")) {
                if (!note.is_string()) throw std::string("/groups/notes");
                report.groupNotes.push_back(note.get<std::string>());
            }
        }
        if (json.contains("kit")) {
            const Json& kit = json["kit"];
            if (!kit.is_object()) throw std::string("/kit");
            report.kit.asked = flag(kit, "asked", "/kit");
            report.kit.written = flag(kit, "written", "/kit");
            report.kit.skipped = optionalText(kit, "skipped", "/kit");
            const std::string kitFile = optionalText(kit, "file", "/kit");
            if (!kitFile.empty()) report.kit.file = pathFromUtf8(kitFile);
            const std::string layout = optionalText(kit, "layout_file", "/kit");
            if (!layout.empty()) report.kit.layoutFile = pathFromUtf8(layout);
            report.kit.pieces = static_cast<int>(whole(kit, "pieces", "/kit"));
            report.kit.placements = static_cast<int>(whole(kit, "placements", "/kit"));
            report.kit.triangles = whole(kit, "triangles", "/kit");
            // Reports before 0.7.0 have no "bundle": their kit is always a file.
            if (kit.contains("bundle")) report.kit.bundle = flag(kit, "bundle", "/kit");
        }
        if (json.contains("gameplay")) {
            const Json& gameplay = json["gameplay"];
            if (!gameplay.is_object()) throw std::string("/gameplay");
            report.gameplay.enabled = flag(gameplay, "enabled", "/gameplay");
            const std::string file = optionalText(gameplay, "file", "/gameplay");
            if (!file.empty()) report.gameplay.file = pathFromUtf8(file);
            report.gameplay.rooms = static_cast<int>(whole(gameplay, "rooms", "/gameplay"));
            report.gameplay.doors = static_cast<int>(whole(gameplay, "doors", "/gameplay"));
            report.gameplay.lights = static_cast<int>(whole(gameplay, "lights", "/gameplay"));
        }
        if (json.contains("licenses")) {
            const Json& licenses = json["licenses"];
            if (!licenses.is_object()) throw std::string("/licenses");
            report.licenses.enabled = flag(licenses, "enabled", "/licenses");
            report.licenses.written = flag(licenses, "written", "/licenses");
            report.licenses.reason = optionalText(licenses, "reason", "/licenses");
            const std::string jsonFile = optionalText(licenses, "json_file", "/licenses");
            if (!jsonFile.empty()) report.licenses.jsonFile = pathFromUtf8(jsonFile);
            const std::string textFile = optionalText(licenses, "text_file", "/licenses");
            if (!textFile.empty()) report.licenses.textFile = pathFromUtf8(textFile);
            report.licenses.items = static_cast<int>(whole(licenses, "items", "/licenses"));
            report.licenses.warnings = static_cast<int>(whole(licenses, "warnings", "/licenses"));
        }
        if (json.contains("part_slots")) {
            const Json& used = array(json, "part_slots", "");
            for (std::size_t i = 0; i < used.size(); ++i) {
                const std::string where = "/part_slots/" + std::to_string(i);
                UsedPartSlot slot;
                slot.name = text(used[i], "name", where);
                slot.base = text(used[i], "base", where);
                slot.object = text(used[i], "object", where);
                if (used[i].contains("label")) slot.label = text(used[i], "label", where);
                report.partSlots.push_back(std::move(slot));
            }
        }
        if (json.contains("lightmap_meshes")) report.lightmapMeshes = whole(json, "lightmap_meshes", "");
        if (json.contains("lod_meshes")) report.lodMeshes = whole(json, "lod_meshes", "");
        if (json.contains("lod_files")) report.lodFiles = whole(json, "lod_files", "");
        if (json.contains("lod_triangles")) {
            const Json& levels = array(json, "lod_triangles", "");
            for (std::size_t i = 0; i < levels.size(); ++i) {
                if (!levels[i].is_number_integer() || levels[i].get<long long>() < 0) {
                    throw std::string("/lod_triangles/" + std::to_string(i));
                }
                report.lodTriangles.push_back(levels[i].get<long long>());
            }
        }
        if (json.contains("materials_file")) {
            const std::string materialsFile = optionalText(json, "materials_file", "");
            if (!materialsFile.empty()) report.materialsFile = pathFromUtf8(materialsFile);
        }
        if (json.contains("budget")) {
            Status budgetStatus;
            if (const std::optional<ExportBudgetReport> budget = exportBudgetFromJson(json["budget"], budgetStatus)) report.budget = *budget;
            if (!budgetStatus.ok()) throw std::string("/budget");
        }
        if (json.contains("instances_file")) {
            const std::string path = optionalText(json, "instances_file", "");
            if (!path.empty()) report.instancesFile = pathFromUtf8(path);
        }
        if (json.contains("instances_data")) {
            const std::string path = optionalText(json, "instances_data", "");
            if (!path.empty()) report.instancesData = pathFromUtf8(path);
        }
        if (json.contains("assembly_file")) {
            const std::string path = optionalText(json, "assembly_file", "");
            if (!path.empty()) report.assemblyFile = pathFromUtf8(path);
        }
        if (json.contains("exterior") && json["exterior"].is_object()) {
            const Json& exterior = json["exterior"];
            const std::string path = text(exterior, "file", "/exterior");
            if (!path.empty()) report.exteriorFile = pathFromUtf8(path);
            const std::string data = text(exterior, "data", "/exterior");
            if (!data.empty()) report.exteriorData = pathFromUtf8(data);
            report.exteriorTriangles = whole(exterior, "triangles", "/exterior");
            report.exteriorBackPlanes = whole(exterior, "back_planes", "/exterior");
        }
        if (json.contains("interior_split") && json["interior_split"].is_object()) {
            const Json& split = json["interior_split"];
            ExportInteriorSplit found;
            found.insideTriangles = whole(split, "inside_triangles", "/interior_split");
            found.outsideTriangles = whole(split, "outside_triangles", "/interior_split");
            found.splitObjects = whole(split, "split_objects", "/interior_split");
            for (const Json& id : array(split, "inside_openings", "/interior_split")) {
                if (!id.is_string()) throw std::string("/interior_split/inside_openings");
                found.insideOpenings.push_back(id.get<std::string>());
            }
            report.interiorSplit = std::move(found);
        }
        if (json.contains("interiors") && json["interiors"].is_object()) {
            const Json& interiors = json["interiors"];
            ExportInteriors found;
            found.rooms = static_cast<int>(whole(interiors, "rooms", "/interiors"));
            if (found.rooms > 0) {
                found.atlas = text(interiors, "atlas", "/interiors");
                found.columns = static_cast<int>(whole(interiors, "columns", "/interiors"));
                found.rows = static_cast<int>(whole(interiors, "rows", "/interiors"));
                found.file = pathFromUtf8(text(interiors, "file", "/interiors"));
                const Json& size = array(interiors, "room_size", "/interiors");
                if (size.size() != found.roomSize.size()) throw std::string("/interiors/room_size");
                for (std::size_t i = 0; i < found.roomSize.size(); ++i) {
                    if (!size[i].is_number()) throw std::string("/interiors/room_size");
                    found.roomSize[i] = size[i].get<double>();
                }
            }
            report.interiors = std::move(found);
        }
        if (json.contains("room_colour") && !json["room_colour"].is_null()) {
            const Json& colour = array(json, "room_colour", "");
            std::array<double, 3> found{};
            if (colour.size() != found.size()) throw std::string("/room_colour");
            for (std::size_t i = 0; i < found.size(); ++i) {
                if (!colour[i].is_number()) throw std::string("/room_colour");
                found[i] = colour[i].get<double>();
            }
            report.roomColour = found;
        }
        if (json.contains("shell_only") && json["shell_only"].is_object()) {
            const Json& shell = json["shell_only"];
            ExportShellOnly found;
            found.triangles = whole(shell, "triangles", "/shell_only");
            found.meshes = whole(shell, "meshes", "/shell_only");
            found.textures = whole(shell, "textures", "/shell_only");
            found.backPlanes = whole(shell, "back_planes", "/shell_only");
            found.leftOutTriangles = whole(shell, "left_out_triangles", "/shell_only");
            report.shellOnly = found;
        }
        if (json.contains("parts") && json["parts"].is_object()) {
            const Json& parts = json["parts"];
            const std::string path = text(parts, "file", "/parts");
            if (!path.empty()) report.partsData = pathFromUtf8(path);
            report.partsPlacements = whole(parts, "placements", "/parts");
            for (const Json& a : array(parts, "assets", "/parts")) {
                ExportPartsAsset asset;
                asset.asset = text(a, "asset", "/parts/assets");
                asset.variant = optionalText(a, "variant", "/parts/assets");
                for (const Json& hidden : array(a, "hidden_parts", "/parts/assets")) {
                    if (!hidden.is_string()) throw std::string("/parts/assets");
                    asset.hiddenParts.push_back(hidden.get<std::string>());
                }
                if (a.contains("materials") && a["materials"].is_object()) {
                    for (const auto& [slot, id] : a["materials"].items()) {
                        if (id.is_string()) asset.materials[slot] = id.get<std::string>();
                    }
                }
                report.partsAssets.push_back(std::move(asset));
            }
        }
        if (json.contains("kept")) report.kept = flag(json, "kept", "");
        if (json.contains("reused_files")) report.reusedFiles = static_cast<int>(whole(json, "reused_files", ""));
        if (json.contains("reused_textures")) report.reusedTextures = static_cast<int>(whole(json, "reused_textures", ""));
        if (json.contains("file_format")) report.format = text(json, "file_format", "");
        if (json.contains("embedded")) report.embedded = flag(json, "embedded", "");
        if (json.contains("link_bundle_file")) report.linkBundleFile = pathFromUtf8(text(json, "link_bundle_file", ""));
        if (json.contains("format_notes")) {
            for (const Json& note : array(json, "format_notes", "")) {
                if (!note.is_string()) throw std::string("/format_notes");
                report.formatNotes.push_back(note.get<std::string>());
            }
        }
        if (json.contains("weight")) {
            Status weightStatus;
            report.weight = exportWeightFromJson(json["weight"], weightStatus);
            if (!weightStatus.ok()) throw std::string("/weight" + weightStatus.where);
        }
        const Json& steps = array(json, "steps", "");
        for (std::size_t i = 0; i < steps.size(); ++i) {
            const std::string where = "/steps/" + std::to_string(i);
            report.steps.push_back({text(steps[i], "step", where), whole(steps[i], "ms", where)});
        }
    } catch (const std::string& where) {
        return bad("The field " + where + " is missing or has the wrong type.", where);
    }
    return result;
}

}

}
