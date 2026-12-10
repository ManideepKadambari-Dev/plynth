#pragma once

#include "ExportBudget.h"
#include "ExportJob.h"
#include "ExportMaterials.h"
#include "LightBudgetPlan.h"
#include "PerformanceReport.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// What one export holds, measured against the project's budget (ExportBudget.h). Core works it out after the
// worker for every export, written or checked only, and adds the check "budget" to the report's checks. The
// export report, "plynth export budget" and the Export window show it.
struct ExportBudgetReport {
    ExportBudget budget;                // the limits it was measured against
    std::string target = "full";        // the project's quality target when it exported (QualityTargets.h)
    int materials = 0;                  // unique materials of building parts (materials file entries without asset)
    std::vector<std::string> materialNames; // the counted materials by name, sorted, for the budget finding
    int furnitureMaterials = 0;         // unique furniture materials, listed, not counted against the budget
    int slotCount = 0;                  // material slots on every written mesh, part slots included
    int maxMeshSlots = 0;               // the most slots on one mesh
    std::string maxSlotsMesh;           // that mesh
    std::vector<ExportTextureOutput> textures; // sorted by file; empty when nothing was written
    long long textureBytes = 0;
    long long drawnTriangles = 0;       // building meshes plus every instance placement
    long long uniqueTriangles = 0;      // building meshes plus each instance mesh once
    std::vector<ExportItemOutput> items; // largest triangles first
    int instanceMeshes = 0;
    int placements = 0;
    long long hiddenFacesRemoved = 0;
    long long hiddenTrianglesRemoved = 0; // the triangles those faces made
    long long ormSavedBytes = 0;        // texture memory the packed ORM images save (textureMemoryBytes)
    PerformanceReport performance;      // draw calls, texture memory and lights, per floor (PerformanceReport.h)
    // The choices of BudgetChoices.h and what they did (issues 249, 252, 258 and 124). All empty when the choice is off.
    LightBudgetOutcome lightBudget;     // the lights the light budget handled, and the ones that lost their shadows
    long long culledProps = 0;          // props that got a cull distance
    std::optional<ExportFarOutput> farOutput; // the far version, when one was made
    Json sheets;                        // what the atlas, trim sheets and baked wear did (ExportJob.h); null when none
    // Issue 248: the part models and meshes left without collision (tiny props and doors and windows, which are walked
    // through), by mesh name, sorted. "no_collision", written only when not empty.
    std::vector<std::string> noCollision;

    bool operator==(const ExportBudgetReport&) const = default;
};

// The memory one texture takes in an engine before compression: 4 bytes a pixel and a third more for its smaller
// copies. The budget report uses it to say what packing saves.
long long textureMemoryBytes(long long pixels);

// One texture the export wrote smaller than its source, because of a texture cap.
struct ExportTextureReduction {
    std::string file;
    int fromWidth = 0;
    int fromHeight = 0;
    int toWidth = 0;
    int toHeight = 0;

    bool operator==(const ExportTextureReduction&) const = default;
};

// The textures of a report written smaller than their source, sorted by file. Empty when every texture kept its
// size, which is always so without texture caps.
std::vector<ExportTextureReduction> reducedTextures(const ExportBudgetReport& report);

// One reduction in plain words: "T_Brick_BaseColor.png from 8192 by 8192 to 2048 by 2048 (each side divided by 4)".
std::string reductionWords(const ExportTextureReduction& reduction);

// Measures one export. materials is the export's material set when it was worked out (null when the export
// stopped before), so a checked only export still counts its materials.
ExportBudgetReport measureExportBudget(const ExportBudget& budget, const ExportWorkerOutput& output,
                                       const ExportMaterialSet* materials);

// The check "budget", name "Game budget", phase scene. Never fail: warning with one finding for each of: more
// building materials than the budget (the finding lists them), a texture wider or taller than its cap when a cap
// is set (only when the worker could not resize it), more drawn triangles than buildingTriangles, an item whose
// one placement has more than itemTriangles (object the asset id or object name), a mesh with more slots than
// maxMeshSlots when the shaping set one, and one for each performance limit the budget sets and the building is over
// (draw calls, texture memory, lights, shadow lights; performanceOver). Pass with "Within the game budget: 12 of 16 materials, 1.2 million of 3
// million triangles." Either message then says how many textures the caps made smaller, when any, and apart from
// that how many one colour pictures were written as 4 by 4 (issue 182, never counted as made smaller).
QualityCheckResult budgetCheck(const ExportBudgetReport& report, const ExportShaping& shaping);

// The report's "budget" object, schema/export-report.schema.json:
//   {"limits": {"materials": 16, "texture_size": 2048, "small_item_texture_size": 1024,
//               "building_triangles": 3000000, "item_triangles": 150000},
//    "materials": 12, "furniture_materials": 9, "slots": 240, "max_mesh_slots": 61, "max_slots_mesh": "SM_Flat_f1",
//    "textures": [{"file", "width", "height", "source_width", "source_height", "bytes", "packed": []}],
//    "texture_bytes": 52000000, "drawn_triangles": 1200000, "unique_triangles": 400000,
//    "items": [{"name", "kind", "placed", "instanced", "small", "triangles"}],
//    "instance_meshes": 14, "placements": 96, "hidden_faces_removed": 1340,
//    "hidden_triangles_removed": 2100}
// The limits also hold "draw_calls", "texture_memory_bytes", "lights" and "shadow_lights", each written only when set,
// and the object holds "performance" (performanceToJson) when the export measured it.
// texture_size and small_item_texture_size are null for full size. Written only when they apply: "target" when
// it is not "full", "reduced": [{"file", "from": [w, h], "to": [w, h]}] when a cap made a texture smaller,
// "source_pixels" on a packed texture, "constant": true on a one colour picture written as 4 by 4, and
// "orm_saved_bytes" when an image was packed and "sheets" (the worker's result, ExportJob.h) when an atlas, trim sheet
// or wear bake ran.
Json exportBudgetToJson(const ExportBudgetReport& report);

// Reads it back. Empty when the object is missing (a report from before this field); BadFile through status
// when a field has the wrong type.
std::optional<ExportBudgetReport> exportBudgetFromJson(const Json& json, Status& status);

// Issue 182. The weight of an export (ExportWeight, ExportBudget.h) in the form of the worker's result and the
// export report: {"before": counts, "after": counts, "cuts": {...}, "file_bytes"}; counts keys "meshes", "objects",
// "stored_triangles", "slots", "textures", "texture_bytes", "texture_memory"; cuts keys "shared_meshes",
// "merged_slots", "constant_textures", "grey_textures", "opaque_alpha_dropped", "duplicate_textures",
// "duplicate_faces", "unused_uv_layers", "unused_colour_layers", "packed_orm". Every key is always written.
Json exportWeightToJson(const ExportWeight& weight);

// Reads it back. Empty when json is null; BadFile through status, with where the bad field, when a field is missing
// or not a whole number of at least 0. The worker leaves "file_bytes" out, so missing reads as 0, and a missing cuts
// key reads as 0.
std::optional<ExportWeight> exportWeightFromJson(const Json& json, Status& status);

// The placements file, export/<Stem>_instances.json, schema/export-instances.schema.json:
//   {"format": "plynth-export-instances", "version": 1, "building": "Flat", "file": "Flat_Instances.fbx",
//    "frame": {"units": "metres", "up": "z"},
//    "meshes": [{"mesh": "SM_ChairOak", "asset": "chair_oak", "kind": "item", "mirrored": false,
//                "slots": 2, "triangles": 3400,
//                "placements": [{"id": "i3", "group": "furniture_r4", "matrix": [16 numbers, row by row]}]}]}
// Meshes sorted by mesh name, placements by id then matrix. Core writes it from the worker's instances into the
// staging folder before the move, only when the worker wrote the instances file.
Json exportInstancesToJson(const ExportInstancesOutput& instances, std::string_view building);

}
