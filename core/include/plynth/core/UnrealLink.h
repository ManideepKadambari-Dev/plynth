#pragma once

#include "EngineLink.h"
#include "Export.h"
#include "ExportGroups.h"
#include "Project.h"
#include "Status.h"
#include "UnrealConnection.h"

#include <nlohmann/json.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// The Unreal Engine link (DESIGN.md section 7.16, owner 2026-11-27, issue 36): the engine link with id
// kUnrealLinkId, in core/src/links/engines/UnrealLink.cpp (the job and result in core/src/links/unreal/). It
// finds editors with findUnrealEditors (UnrealConnection.h), its prepare step is runExport with the unreal profile
// (ExportJob.h), and it delivers by writing an Unreal job file and having the Plynth Link plugin run the Plynth script:
//   runUnrealCommand(editor, "\"<unreal scripts>/plynth_link.py\" \"<work>/unreal_job.json\"", ExecuteFile)
// The script (engines/unreal/plynth_link.py, run by the plugin through Unreal's Python plugin) imports what the job lists, writes the result
// file the job names, and prints one line "plynth_link: ok" or "plynth_link: error <code>". Core reads the result
// file; a missing or bad one is EngineFailed with the last output lines.
//
// Where it goes (Unreal 2.0, job version 4): in the open project, Content/Plynth/<Building>/ (made with Content/Plynth/
// when missing), where Building is exportFileStem of the project name. One send makes one Blueprint actor class,
// BP_<Building>, built from the shared kit and as few meshes as possible:
//   <Building>/BP_<Building>   the building: components under one Root scene component
//   Meshes/Shell/              per floor the walls, floors and ceilings as meshes of their own (0.5.5, ExportShaping
//                              surfacesApart), what the kit does not cover, and one glass mesh for the whole building
//                              (glassTogether)
//   Meshes/Parts/              SM_<Building>_<PartKind>_<hash6>, one per distinct Plynth-made part that stays apart,
//                              and SM_<Building>_Merged_<floor>[_<n>], the small parts of each floor joined (0.6.0,
//                              ExportShaping mergeParts)
//   Meshes/Openings/           door leaves and window sashes, one per distinct shape
//   Meshes/Far/                far proxy and far glass meshes, on unless the project turned them off
//   Materials/  Textures/      what the Plynth module makes from the materials file, only with Pack with materials
// and, shared by every building of the project:
//   Kit/<Kind>/SM_Kit_<Kind>_<L>x<H>x<T>_<hash12>   (kUnrealKitContentPath, matched by geometry only)
//   Library/                   shared library assets and the master material (kUnrealLibraryContentPath)
//   Classes/                   BP_PlynthDoor, BP_PlynthWindow, BP_PlynthLight and the interfaces
//                              (kUnrealClassesContentPath)
// Components of BP_<Building>: Shell_<floor> (StaticMesh), Kit_<piece>_<m> and Part_<hash6>_<m> (instanced, one per
// mesh and material set), Lib_<asset>_<variant>, Door_<opening> and Window_<opening> (child actors of the user's
// class or Plynth's), Light_<id>, Footprint (closed spline), FrontDoor (arrow), Far_Proxy and Far_Glass. Plynth only
// touches components it made (component tag PlynthMade, hash tag PlynthHash:<sha1>); a component or material the
// user added is never changed or removed. The building is spawned once, on the first send, and later sends never move,
// spawn or delete placed copies.
// The description of those components is not in the job: core writes it to the engine neutral assembly file
// (ExportAssembly.h), which the job names. The gameplay data and license report files are copied as plain files to
// Plynth/<Building>/Data/ in the project folder, beside Content and not in it; the result names them by that path
// relative to the project folder. Every asset gets the metadata tags PlynthBuilding, PlynthProject and PlynthJob. A
// building folder whose PlynthProject names another project folder is never written into: EngineFailed
// "Content/Plynth/<Building> belongs to the Plynth project <folder>. Rename this project.". A kit piece whose name
// exists with another full hash fails the send with import_failed, never overwriting it.
// Only what changed is imported: the assembly marks each mesh, material and texture "changed" from the sent record
// (EngineLink.h readSentRecord), and the editor also imports any asset that is missing. Updates import over the same
// asset paths so references stay.
// Upgrade and remove (job "blueprint.upgrade_old" and "action"): upgrade replaces the loose actors of an older send
// (tags "Plynth:<Building>", "Plynth:<Building>:Openings", ":Lights", ":Spots" and "PlynthSlot:<Building>") by one
// BP_<Building> placed where the old building's group actor stood, in one undo step, and the cleanup deletes the old
// per building meshes, kit and HingedPiece assets; an old asset that a level which is not open still uses is kept and
// that level is listed in the result as old_actors_elsewhere. Remove destroys every copy of BP_<Building> and any
// older loose actors in the open level; with "remove.folder" it also deletes the building's own assets in
// Content/Plynth/<Building>/ and then each shared kit piece it placed that nothing uses any more. Library assets are
// never deleted, and an asset another level or asset uses is kept with what it needs (result "used_elsewhere").
// Until the assembly writer lands, the job also lists the version 3 building sections ("meshes", "instances",
// "parts" and the kit's "file" and "pieces"), so the editor side keeps working while it moves to the assembly.

inline constexpr std::string_view kUnrealContentRoot = "/Game/Plynth";
// Issue 168: the shared library of the project, one for every building (EngineLibrary.h).
inline constexpr std::string_view kUnrealLibraryContentPath = "/Game/Plynth/Library";
// Unreal 2.0: the kit shared by every building of the project, and Plynth's own door, window and light classes.
inline constexpr std::string_view kUnrealKitContentPath = "/Game/Plynth/Kit";
inline constexpr std::string_view kUnrealClassesContentPath = "/Game/Plynth/Classes";
// Issue 123: the data layer every building's inside goes on when its link splits the inside off, shared by all
// buildings. The Python side has the same path (steps/data_layers.py); it is not a user setting.
inline constexpr std::string_view kUnrealInteriorDataLayerPath = "/Game/Plynth/DataLayers/DL_Plynth_Interiors";
// The Blueprint of a building is BP_<Building>.
inline constexpr std::string_view kUnrealBlueprintPrefix = "BP_";
// How the building is made in the editor: "blueprint" is one Blueprint with components; "level_instance" is the
// fallback route, a level of loose actors placed as a Level Instance. Set once from the spike's result
// (notes/wip/spike-237.md); the Python side supports only this route.
enum class UnrealRoute { Blueprint, LevelInstance };
inline constexpr UnrealRoute kUnrealRoute = UnrealRoute::Blueprint;
// "blueprint" or "level_instance".
std::string_view unrealRouteName(UnrealRoute route);
// The Blueprint's asset name for a building, BP_<Building>.
std::string unrealBlueprintName(std::string_view building);
inline constexpr std::string_view kUnrealLinkScript = "plynth_link.py";
inline constexpr std::string_view kUnrealJobFileName = "unreal_job.json";
inline constexpr std::string_view kUnrealResultFileName = "unreal_result.json";
inline constexpr std::string_view kUnrealJobFormat = "plynth-unreal-job";
inline constexpr std::string_view kUnrealResultFormat = "plynth-unreal-result";
// Job version 4 (Unreal 2.0). A version 3 job (schema/unreal-job.v3.schema.json) is no longer written or read by the
// editor side. Result version 2 adds blueprint, components_added, components_changed, components_removed,
// old_actors_elsewhere and perf; a version 1 result still reads.
inline constexpr int kUnrealJobVersion = 4;
inline constexpr int kUnrealResultVersion = 2;
// The most material slots one Nanite mesh takes in the engine versions Plynth supports.
inline constexpr int kUnrealMaxMeshSlots = 64;

// The Plynth scripts Unreal runs (the engines/unreal/ folder of the repository): the first folder holding
// kUnrealLinkScript of the PLYNTH_UNREAL_SCRIPTS environment variable, the folder "unreal" next to the running
// program, and in a developer build the source tree's engines/unreal/ folder. Empty when none does.
inline constexpr std::string_view kUnrealScriptsVariable = "PLYNTH_UNREAL_SCRIPTS";
std::filesystem::path unrealScriptsFolder();

// The folders of Content/Plynth that hold what every building shares, which no building may take as its own folder
// (any case), and what a building of such a name gets after it.
inline constexpr std::array<std::string_view, 5> kUnrealReservedBuildingNames = {"Library", "Kit", "Shared", "Classes",
                                                                                 "DataLayers"};
inline constexpr std::string_view kUnrealReservedNameSuffix = "_Building";

// The building's folder name in Content/Plynth: exportFileStem(projectName), with kUnrealReservedNameSuffix after a
// name of kUnrealReservedBuildingNames.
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
    int perfSeconds = 0; // frame time sample length in seconds (issue 243, test only); 0 for none
};

// Makes the job file the script reads, in the form of schema/unreal-job.schema.json:
//   {"format": "plynth-unreal-job", "version": 4, "action": "send" | "remove" (issue 242) | "clean_shared" (issue 220),
//    "job_id": "link-3f9a07c1", "plynth_version": "0.5.3",
//    "building": "My_Flat", "project_folder": "D:/Projects/My Flat",
//    "content_path": "/Game/Plynth/My_Flat", "source_folder": "D:/Projects/My Flat/build/links/unreal/out",
//    "pack_materials": true,
//    "send": {"shell": true, "openings": true, "props": true} (issue 241; "grouped" is not in the job any more, the
//             Blueprint holds the groups as components),
//    "blueprint": {"name": "BP_My_Flat", "route": "blueprint" | "level_instance", "upgrade_old": true,
//                  "classes": {"door": null or "/Game/...", "window": null or "/Game/...", "light": null or "/Game/..."},
//                  "type": null or "House" (issue 246, the actor tag Type.House)},
//    "assembly_file": "My_Flat_assembly.json" or null until the export wrote one (ExportAssembly.h),
//    "world": {"spatially_loaded": true, "hlod_layer": null or "/Game/..."} (issue 247),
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
//    "kit": null or {"content_path": "/Game/Plynth/Kit", and while the editor side still reads the version 3 form
//                    "file": "My_Flat_Kit.fbx", "pieces": ["SM_Kit_Wall_50x300x20_3f9a07", ...]},
//    "materials_file": "My_Flat_materials.json" or null,
//    "data_files": ["My_Flat_gameplay.json", "My_Flat_licenses.json"],
//    "level": {"place_actors": true, "tag": "Plynth:My_Flat", "starter_level": true},
//    "looks": {"variation": null or {"tint": [r, g, b], "wear", "dirt", "random"},
//              "copies": [{"label": "My_Flat2", "tint", "wear", "dirt", "random"}], "shape_wear": true,
//              "far_glass": null or {"distance": 60}, "fake_interiors": false}
//             (issues 245, 253 and 257; only when one of them is set, unrealLooksJson), shell_only (only when true),
//    "nanite": false, "lods": false, "light_distance": 25 (each only when the link's setting is not the default: Nanite
//              on, distance versions on, lights fading out at kDefaultLightDistance metres),
//    "cheap_small_props": false (issue 274, only when the link turns it off: small props keep Lumen's distance
//              fields and tiny ones keep their collision),
//    "merge_parts": false (0.6.0, only when the link turns it off: every small part and placed kit piece keeps a
//              component of its own),
//    "openings": "always", "openings_radius": 12 (each only when not the default: doors and windows are still meshes
//              and become real actors within kDefaultOpeningsRadius metres of the player),
//    "packed_level": true (issue 276, only when the link's packedLevel is on: also make LV_<Building>_Packed and
//              BPP_<Building> in the building's folder),
//    "quick_first": true (0.7.0, only with action "send" and a library manifest: when this is the first send of the
//              building and making its library furniture would take long, show the building with plain boxes in place of
//              the missing furniture and answer with "stand_ins"; the same job without this key then builds the rest),
//    "light_scale": 0.005 (0.6.0, only when the link sets one: every light gets that share of its real lumens instead
//              of the share the editor side takes from the level's sun or moon),
//    "export_choices": {"streaming_textures": [...], "far_proxy": {...}, "cull_classes": [{"name": "tiny",
//                       "max_side": 0.15, "distance": 10}, ...]} (only what the export made; cull_classes only with the
//                       project's cull budget on),
//    "checks": null or {"expected_bounds": {"min": [x, y, z], "max": [x, y, z]}, "screenshot": "D:/.../shot.png",
//                       "swap_probe": "Wall_w3_Left" or null, "perf": null or {"seconds": 10}},
//    "remove": {"folder": true} (only with action "remove", issue 242: whether the content folder goes too),
//    "clean": {"dry_run": true} (only with action "clean_shared", issue 220: true lists the unused shared material
//             instances and textures, false deletes them; "only": ["/Game/Plynth/Shared/..."] is added only with
//             dry_run false and limits the deletion to those assets, the ones still unused),
//    "result_file": "D:/Projects/My Flat/build/links/unreal/unreal_result.json"}
// A remove job has no "meshes" and its other building sections are ignored; its source folder need not exist. A
// clean_shared job is the same: it touches no building, only /Game/Plynth/Shared. Each
// shared material instance and texture that no asset outside the shared folder uses, and that no kept shared asset
// uses, is "removed" in the result (or "would_remove" in a dry run); every other one is "unchanged".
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

// The job's "looks" from a link's options: the Blueprint's variation, the placed copies with their own, whether the
// meshes carry the baked shape layer (shared.bakeWear), the far glass distance with the mean colour of the rooms
// behind it when that is known, and the fake interiors. Null when none of them is set.
Json unrealLooksJson(const EngineLinkOptions& options, const SharedExportOptions& shared = {},
                     const std::optional<std::array<double, 3>>& roomColour = {});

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
//   {"format": "plynth-unreal-result", "version": 2, "job_id", "ok": true, "error": null or {"code", "message"},
//    "engine_version": "5.8.0", "project_name": "MyGame", "content_path": "/Game/Plynth/My_Flat",
//    "assets": [{"path", "kind", "action"}], "actors": [{"label", "asset", "action"}],
//    "user_slots": [{"mesh", "slot", "material", "state": "kept" or "gone"}] (optional, missing reads as none),
//    "instances": 96 (optional, the instances placed; missing reads as 0),
//    "shader_permutations": 4 (optional, issue 254: the shader permutations of the master the send uses; missing
//    reads as 0),
//    "blueprint": "/Game/Plynth/My_Flat/BP_My_Flat" (optional, version 2),
//    "components_added": 4, "components_changed": 1, "components_removed": 0 (optional, version 2, missing reads as 0),
//    "old_actors_elsewhere": ["/Game/Maps/L_Town"] (optional, version 2),
//    "used_elsewhere": ["/Game/Maps/L_Town"] (optional, version 2, after a remove: what still uses the building, so it
//                      and what it needs were kept),
//    "removed": true (optional, version 2, after a remove job),
// Assets of a clean_shared job have action "removed", "would_remove" (dry run) or "unchanged" (still used).
//    "perf": {"frame_ms": 6.2, "memory_mb": 840} (optional, version 2, only after a perf check),
//    "interior": {"blueprint": "/Game/Plynth/My_Flat/BP_My_Flat_Interior", "data_layer": "/Game/Plynth/DataLayers/DL_Plynth_Interiors"
//                 or null} (optional, version 2, issue 123: only when the send split the inside off; data_layer is null
//                 when the open level has no World Partition),
//    "packed": {"blueprint": "/Game/Plynth/My_Flat/BPP_My_Flat", "level": "/Game/Plynth/My_Flat/LV_My_Flat_Packed"}
//              (optional, version 2, issue 276: only when the job asked for packed_level and both were made),
//    "stand_ins": 42 (optional, version 2, 0.7.0: only after a quick_first job that left library meshes as plain boxes),
//    "checks": [{"id", "status", "message"}], "screenshot": null or "D:/.../shot.png", "ms": 5400}
// Error codes: "not_editor" (run outside the editor), "bad_job", "folder_taken" (the folder belongs to another
// project), "import_failed", "material_failed", "level_failed", "plugin_not_loaded" (the Plynth Link plugin is not loaded
// with this protocol; the send reads it as engine_plugin_missing).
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
    int standIns = 0;  // library meshes that are plain boxes until the job runs again without quick_first
    int shaderPermutations = 0; // switch and override combinations of the master the instances use
    // Result version 2.
    std::string blueprint;                         // the Blueprint's path; empty when none was made
    int componentsAdded = 0;
    int componentsChanged = 0;
    int componentsRemoved = 0;
    std::vector<std::string> oldActorsElsewhere;   // levels that are not open and still hold actors of an older send
    std::vector<std::string> usedElsewhere;        // after a remove: levels and assets that still use the building
    bool removed = false;                          // a remove job took the building out
    // The frame time and memory a perf check measured (issue 243, test only).
    struct Perf {
        double frameMs = 0;
        double memoryMb = 0;

        bool operator==(const Perf&) const = default;
    };
    std::optional<Perf> perf;
    // Issue 123: the inside of the building in its own Blueprint, on a World Partition data layer when the level has one.
    struct Interior {
        std::string blueprint;
        std::string dataLayer; // empty when the result's data_layer is null

        bool operator==(const Interior&) const = default;
    };
    std::optional<Interior> interior;
    // Issue 276: the packed level version of the building.
    struct Packed {
        std::string blueprint;
        std::string level;

        bool operator==(const Packed&) const = default;
    };
    std::optional<Packed> packed;
    std::vector<UnrealCheck> checks;
    std::vector<EngineNotExact> materialNotExact; // "material_not_exact" (optional, missing reads as none)
    std::filesystem::path screenshot;
    long long ms = 0;
};

UnrealResult readUnrealResult(const Json& result, std::string_view jobId);

// Issue 271: Unreal Engine's lighting (Lumen) lets light through walls thinner than this, in metres. Issue 287: and
// through slabs thinner than this.
inline constexpr double kUnrealMinLumenWallThickness = 0.10;

// The plain sentences a send adds to the report's notes (EngineLinkReport::notes, said once per send, never warnings)
// about the plan's walls that are thinner than kUnrealMinLumenWallThickness, one sentence for each floor that has some,
// naming up to five wall ids and the thinnest thickness, for example "Floor 1 has 3 walls thinner than 0.10 m (w4, w7,
// w9, thinnest 0.06 m): light may leak through them in Unreal Engine. Make them at least 0.10 m thick." After it, for
// a floor whose slab (Floor::slabThickness, the slab above the floor) is thinner too: "Floor 1 has a slab 0.06 m thick
// above it, thinner than 0.10 m: light may leak through it in Unreal Engine. Make it at least 0.10 m thick." Empty when
// nothing is. Thickness comes from the plan as built; nothing is changed.
std::vector<std::string> unrealLumenNotes(const Plan& plan);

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
