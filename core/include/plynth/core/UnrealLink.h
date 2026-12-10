#pragma once

#include "EngineLink.h"
#include "Export.h"
#include "ExportGroups.h"
#include "Project.h"
#include "Status.h"
#include "UnrealRemote.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The Unreal Engine link (DESIGN.md section 7.16, owner 2026-11-27, issue 36): the engine link with id
// kUnrealLinkId, in core/src/links/engines/UnrealLink.cpp (the job and result in core/src/links/unreal/). It
// finds editors with findUnrealEditors (UnrealRemote.h), its prepare step is runExport with the unreal profile
// (ExportJob.h), and it delivers by writing an Unreal job file and running the Plynth script inside the editor:
//   runUnrealCommand(editor, "\"<unreal scripts>/plynth_link.py\" \"<work>/unreal_job.json\"", ExecuteFile)
// The script (engines/unreal/plynth_link.py, run by Unreal's own Python) imports what the job lists, writes the result
// file the job names, and prints one line "plynth_link: ok" or "plynth_link: error <code>". Core reads the result
// file; a missing or bad one is EngineFailed with the last output lines.
//
// Where it goes: in the open project, Content/Plynth/<Building>/ (made with Content/Plynth/ when missing), where
// Building is exportFileStem of the project name:
//   Meshes/     SM_<Building>[_<Group>]_<floor> per floor, _Glass for translucent faces, _2 and on past
//               kUnrealMaxMeshSlots slots; the instance meshes SM_<Asset>
//   Kit/        SM_Kit_<id>, when the kit is on
//   Textures/   the textures of the materials file, only with Pack with materials
//   Materials/  what the Plynth module makes from the materials file, only with Pack with materials
// The gameplay data and license report files are copied as plain files to Plynth/<Building>/Data/ in the project
// folder, beside Content and not in it, so the editor never offers to import them; the result names them by that
// path relative to the project folder.
// A material slot whose material in the editor is the user's own (not one this building's link made, and not
// the engine's default) is never changed by an update, also when the mesh is imported again; the result lists it
// in user_slots.
//   Openings/   SM_<floor>_<opening>_Leaf and _Sash, the door leaves and window sashes that swing, each with its
//               pivot on its hinge, when the export wrote <Building>_openings.json (listed in data_files)
//   Blueprints/ BP_<Building>_HingedPiece, the actor the pieces are placed with: a mesh that simulates physics and a
//               constraint on the hinge, so doors swing in play
//   Levels/     L_<Building>, a starter level with sky, sun, fog, exposure and reflections, made once when the
//               job's level.starter_level is true and never over a level that exists
// Every asset gets the metadata tags PlynthBuilding (the building name), PlynthProject (the project folder) and
// PlynthJob. A building folder whose PlynthProject names another project folder is never written into:
// EngineFailed "Content/Plynth/<Building> belongs to the Plynth project <folder>. Rename this project.".
// Updates import over the same asset paths (reimport in place), so actors that use them keep their place; an
// asset of this building that the new job no longer lists is deleted.
// With Pack with materials off, meshes keep their named material slots with Unreal's default material, and no
// texture or material asset is made (assets of an earlier run with it on are deleted).
// The level: each group has one actor in the open level, label <Building>_<Group> (or <Building>), holding its
// first mesh; the group's other meshes and its instances are actors attached to it. All carry the tag
// "Plynth:<Building>" and sit at the origin the first time. An actor of this building that exists is kept where the
// user moved it; one whose mesh is gone is removed. The level is not saved; the editor marks it changed.

inline constexpr std::string_view kUnrealContentRoot = "/Game/Plynth";
// Issue 168: the shared library of the project, one for every building (EngineLibrary.h).
inline constexpr std::string_view kUnrealLibraryContentPath = "/Game/Plynth/Library";
inline constexpr std::string_view kUnrealLinkScript = "plynth_link.py";
inline constexpr std::string_view kUnrealJobFileName = "unreal_job.json";
inline constexpr std::string_view kUnrealResultFileName = "unreal_result.json";
inline constexpr std::string_view kUnrealJobFormat = "plynth-unreal-job";
inline constexpr std::string_view kUnrealResultFormat = "plynth-unreal-result";
inline constexpr int kUnrealJobVersion = 3;
inline constexpr int kUnrealResultVersion = 1;
// The most material slots one Nanite mesh takes in the engine versions Plynth supports.
inline constexpr int kUnrealMaxMeshSlots = 64;

// The Plynth scripts Unreal runs (the engines/unreal/ folder of the repository): the first folder holding
// kUnrealLinkScript of the PLYNTH_UNREAL_SCRIPTS environment variable, the folder "unreal" next to the running
// program, and in a developer build the source tree's engines/unreal/ folder. Empty when none does.
inline constexpr std::string_view kUnrealScriptsVariable = "PLYNTH_UNREAL_SCRIPTS";
std::filesystem::path unrealScriptsFolder();

// The building's folder name in Content/Plynth: exportFileStem(projectName).
std::string unrealBuildingName(std::string_view projectName);

// What the job asks the script to check after the import, for the headless test. Empty in a normal delivery.
struct UnrealJobChecks {
    bool enabled = false;
    std::optional<ExportBounds> expectedBounds; // world bounds of the walls in metres (ExportJob.h)
    std::filesystem::path screenshot;           // where to save a picture of the level; empty for none
    // Headless test only: before the import, the script puts the engine's own BasicShapeMaterial on this slot of
    // the mesh that has it, as a user would, and the check "user_slots" then fails unless it is still there after
    // the import. Empty for none.
    std::string swapProbe;
};

// Makes the job file the script reads, in the form of schema/unreal-job.schema.json:
//   {"format": "plynth-unreal-job", "version": 3, "job_id": "link-3f9a07c1", "plynth_version": "0.2.0",
//    "building": "My_Flat", "project_folder": "D:/Projects/My Flat",
//    "content_path": "/Game/Plynth/My_Flat", "source_folder": "D:/Projects/My Flat/build/links/unreal/out",
//    "pack_materials": true, "grouped": false,
//    "send": "all" | "shell" | "parts" (issue 169; steps run as UnrealLink.h's "send" section says),
//    "quality": {"target": "mobile", "nanite": false, "lod_count": 3, "collision": "simple", "extras": []}
//              (only when the project's quality target is a registered one other than "full"),
//    "meshes": [{"group": "building", "file": "My_Flat.fbx", "actor": "My_Flat",
//                "assets": [{"asset": "SM_My_Flat_f1", "translucent": false},
//                           {"asset": "SM_My_Flat_f1_Glass", "translucent": true}]}],
//    "instances": null or {"file": "My_Flat_Instances.fbx", "placements_file": "My_Flat_instances.json"},
//    "library": null or {"content_path": "/Game/Plynth/Library", "manifest_file": "My_Flat_library.json"}
//               (issue 168; the manifest is engine neutral, EngineLibrary.h),
//    "parts": null or {"placements_file": "My_Flat_parts.json",
//                      "meshes": [{"group": "building", "file": "My_Flat_Parts.fbx", "actor": "My_Flat_Parts",
//                                  "assets": [{"asset": "SM_My_Flat_Parts_f1", "translucent": false}]}]}
//               (issue 169; every part but the shell's walls, floors, slabs, ceilings and roofs),
//    "kit": null or {"file": "My_Flat_Kit.fbx", "pieces": ["SM_Kit_Wall_50x300x20_3f9a07", ...]},
//    "materials_file": "My_Flat_materials.json" or null,
//    "data_files": ["My_Flat_gameplay.json", "My_Flat_licenses.json"],
//    "level": {"place_actors": true, "tag": "Plynth:My_Flat", "starter_level": true},
//    "checks": null or {"expected_bounds": {"min": [x, y, z], "max": [x, y, z]}, "screenshot": "D:/.../shot.png",
//                       "swap_probe": "Wall_w3_Left" or null},
//    "result_file": "D:/Projects/My Flat/build/links/unreal/unreal_result.json"}
// materials_file is the export's materials file (ExportMaterials.h, schema/export-materials.schema.json) inside
// source_folder; null when pack_materials is false. The Plynth module in the editor makes everything of the
// materials from it: textures, parent materials, class instances, one instance per material and the slots. Core
// knows nothing of how. The slot names of the meshes are the file's slots.
// Paths are absolute, UTF-8, forward slashes; file entries are inside source_folder. meshes are the export's
// group files: file as written, actor its stem, group the group id (the walls group is "structure"). assets are
// the meshes of the group's file as the worker reported them, in file order; the first is the group's actor's
// mesh. A file the worker listed no meshes for gets one asset, "SM_" and its stem. instances is null when the
// export wrote no instances file. data_files also lists the kit layout when the kit was written.
Json makeUnrealJob(const EngineDelivery& delivery, const UnrealJobChecks& checks,
                   const std::filesystem::path& resultFile);

// One check the script ran (headless test only). status "pass", "warning" or "fail". Ids: "scale" (the meshes'
// box in centimetres holds expected_bounds times 100, Y mirrored as Unreal's FBX import does, within 0.5 cm,
// and reaches past it by at most 50 cm for the walls group "structure" when grouped, or 300 cm for the whole
// building otherwise, as roof overhangs and steps reach past the walls, or by twice the walls' largest size when that is
// more, as a roof ridge and the site reach further), "normals" (no mesh has degenerate or
// missing normals), "collision" (every static mesh has simple collision, used as complex), "textures" (every texture asset
// exists, normal maps use normal map compression, data maps are not sRGB), "material_slots" (every mesh's slot
// names are the materials file's slots, each holds the Plynth instance of its material or the user's own),
// "actors" (one actor per mesh with the building's tag), "nanite" (every mesh without a translucent slot has
// Nanite on, and no mesh has more than kUnrealMaxMeshSlots slots), "placements" (each instance mesh has as many
// instances in the level as the placements file lists), "user_slots" (only with a swap probe: the probe slot kept
// the user's material), "parents" (every parent material compiled with each of its static switches on, one at
// a time), "shader_budget" (issue 254: every static switch of the master and every master material the send keeps
// is on the agreed list of engines/unreal/plynth_unreal/shader_budget.py), "openings" (every door leaf and window sash has its mesh with collision and one actor, and the
// Blueprint that makes them swing exists) and "lighting" (the starter level exists, when the job asked for it).
struct UnrealCheck {
    std::string id;
    std::string status;
    std::string message;

    bool operator==(const UnrealCheck&) const = default;
};

// The result file, in the form of schema/unreal-result.schema.json:
//   {"format": "plynth-unreal-result", "version": 1, "job_id", "ok": true, "error": null or {"code", "message"},
//    "engine_version": "5.8.0", "project_name": "MyGame", "content_path": "/Game/Plynth/My_Flat",
//    "assets": [{"path", "kind", "action"}], "actors": [{"label", "asset", "action"}],
//    "user_slots": [{"mesh", "slot", "material", "state": "kept" or "gone"}] (optional, missing reads as none),
//    "instances": 96 (optional, the instances placed; missing reads as 0),
//    "shader_permutations": 4 (optional, issue 254: the shader permutations of the master the send uses; missing
//    reads as 0),
//    "checks": [{"id", "status", "message"}], "screenshot": null or "D:/.../shot.png", "ms": 5400}
// Error codes: "not_editor" (run outside the editor), "bad_job", "folder_taken" (the folder belongs to another
// project), "import_failed", "material_failed", "level_failed".
struct UnrealResult {
    Status status; // BadFile when a field is missing or has the wrong type, or job_id differs
    bool ok = false;
    std::string errorCode;
    std::string errorMessage;
    std::string engineVersion;
    std::string projectName;
    std::string contentPath;
    std::vector<EngineAssetResult> assets;
    std::vector<EngineActorResult> actors;
    std::vector<EngineSlotResult> userSlots;
    int instances = 0; // instances placed
    int shaderPermutations = 0; // switch and override combinations of the master the instances use
    std::vector<UnrealCheck> checks;
    std::vector<EngineNotExact> materialNotExact; // "material_not_exact" (optional, missing reads as none)
    std::filesystem::path screenshot;
    long long ms = 0;
};

UnrealResult readUnrealResult(const Json& result, std::string_view jobId);

// The Unreal Editor command line programs of an install folder, for the headless test only: Plynth itself never
// starts Unreal. UnrealEditor-Cmd.exe and UnrealEditor.exe under <root>/Engine/Binaries/Win64. Empty paths when
// they are not there.
struct UnrealInstall {
    std::filesystem::path root;
    std::filesystem::path editorCmd;
    std::filesystem::path editor;
};
UnrealInstall unrealInstallAt(const std::filesystem::path& root);

}
